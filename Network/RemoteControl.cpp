#include "RemoteControl.hpp"

#include <QDataStream>
#include <QEvent>
#include <QIODevice>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QWidget>

#include "MessageClient.hpp"

#include "moc_RemoteControl.cpp"

namespace
{
  int constexpr poll_interval {200}; // milliseconds

  // the commands this version carries out
  quint32 const supported_commands[] =
    {
      RemoteControl::GetCapabilities,
      RemoteControl::SetFrequency,
      RemoteControl::SetBand,
      RemoteControl::SetMode,
      RemoteControl::SetSlot,
      RemoteControl::SetOffsets,
    };

  // radios that round to 10, 20 or 100 Hz can't report exactly what we
  // asked for
  quint64 constexpr coarsest_step {100};

  quint64 difference (quint64 a, quint64 b)
  {
    return a > b ? a - b : b - a;
  }

  QByteArray encode (quint32 number, quint32 type, RemoteControl::Outcome outcome, RemoteControl::Problem const& problem)
  {
    QByteArray result;
    QDataStream out {&result, QIODevice::WriteOnly};
    out << number << type << static_cast<quint8> (outcome) << problem.code.toUtf8 () << problem.reason.toUtf8 ();
    return result;
  }
}

RemoteControl::RemoteControl (MessageClient * client, QString const& app_name, QString const& app_version
                              , bool accepting, Window * window, QObject * parent)
  : QObject {parent}
  , client_ {client}
  , app_name_ {app_name}
  , app_version_ {app_version}
  , accepting_ {accepting}
  , window_ {window}
  , dial_frequency_ {0}
  , tx_on_ {false}
  , tx_enabled_ {false}
{
  clock_.start ();
  connect (client_, &MessageClient::remote_message, this, &RemoteControl::handle_message);
  connect (client_, &MessageClient::heartbeat_sent, this, &RemoteControl::announce);
  connect (&poll_timer_, &QTimer::timeout, this, [this] {
      send_state (false);
      continue_change ();
    });
  poll_timer_.start (poll_interval);

  // once the event loop is running and the main window is complete
  QTimer::singleShot (0, this, &RemoteControl::announce);
}

RemoteControl::~RemoteControl ()
{
}

void RemoteControl::set_accepting (bool accepting)
{
  accepting_ = accepting;
  announce ();
}

void RemoteControl::note_stop (QString const& reason)
{
  // look now, transmit may have started since the last poll
  send_state (false);
  if (tx_on_ && pending_stop_.isEmpty ())
    {
      pending_stop_ = reason;
    }
}

void RemoteControl::radio_failed (QString const& reason)
{
  note_stop ("radio-error");
  if (Change::None != change_.stage)
    {
      finish_change (Outcome::Failed, {"radio-error", reason});
    }
}

void RemoteControl::watch_operator (QObject * button)
{
  button->installEventFilter (this);
}

bool RemoteControl::eventFilter (QObject * object, QEvent * event)
{
  if (QEvent::MouseButtonRelease == event->type ())
    {
      auto const * widget = qobject_cast<QWidget *> (object);
      if (widget && widget->rect ().contains (static_cast<QMouseEvent *> (event)->pos ()))
        {
          note_stop ("operator");
        }
    }
  else if (QEvent::KeyPress == event->type ()
           && Qt::Key_Space == static_cast<QKeyEvent *> (event)->key ())
    {
      note_stop ("operator");
    }
  return false;                 // only watching
}

void RemoteControl::announce ()
{
  send_capabilities ();
  send_state (true);
}

void RemoteControl::send_capabilities ()
{
  QByteArray body;
  QDataStream out {&body, QIODevice::WriteOnly};
  out << protocol_version << app_name_.toUtf8 () << app_version_.toUtf8 ()
      << accepting_ << max_time_limit << keep_alive_timeout
      << static_cast<quint32> (sizeof supported_commands / sizeof supported_commands[0]);
  for (auto command : supported_commands)
    {
      out << command;
    }
  client_->send_remote (Capabilities, body);
}

void RemoteControl::send_state (bool always)
{
  State s;
  if (!window_->read (s)) return;

  // until the radio answers, what it last said still stands
  if (s.confirmed) dial_frequency_ = s.dial_frequency;

  bool const tx_on {s.tx_enabled || s.transmitting};
  if ((tx_on && !tx_on_) || (s.tx_enabled && !tx_enabled_))
    {
      // started, or enabled again while the last message was ending
      pending_stop_.clear ();
    }
  else if (!tx_on && tx_on_)
    {
      last_stop_ = pending_stop_.isEmpty () ? QString {"program"} : pending_stop_;
      pending_stop_.clear ();
    }
  tx_on_ = tx_on;
  tx_enabled_ = s.tx_enabled;

  quint32 const permission_left {0}; // until remote transmit is added
  QByteArray body;
  QDataStream out {&body, QIODevice::WriteOnly};
  out << accepting_ << s.online << s.monitoring << dial_frequency_
      << (dial_frequency_ ? window_->band_of (dial_frequency_) : QString {}).toUtf8 () << s.mode.toUtf8 () << s.submode.toUtf8 ()
      << s.tx_first << s.cq_running << s.tx_enabled << s.transmitting
      << s.tx_message << s.cq_message.toUtf8 () << s.rx_offset << s.tx_offset
      << permission_left << last_stop_.toUtf8 ();
  if (always || body != last_state_)
    {
      last_state_ = body;
      client_->send_remote (ControlState, body);
    }
}

void RemoteControl::forget_old_answers ()
{
  for (auto i = answers_.begin (); i != answers_.end ();)
    {
      if (!i->result.isEmpty () && clock_.elapsed () - i->time > result_lifetime)
        {
          i = answers_.erase (i);
        }
      else
        {
          ++i;
        }
    }
}

void RemoteControl::answer (QString const& key, quint32 number, quint32 type, Outcome outcome, Problem const& problem)
{
  auto& entry = answers_[key];
  entry.result = encode (number, type, outcome, problem);
  entry.time = clock_.elapsed ();
  // the state first, so it is up to date when the result arrives
  send_state (false);
  client_->send_remote (Result, entry.result);
}

// MessageClient only passes these on when "Accept UDP requests" is on
void RemoteControl::handle_message (quint32 type, QString const& id, QByteArray const& body, QString const& sender)
{
  if (!accepting_ || id != client_->id () || type < GetCapabilities) return;

  QDataStream in {body};
  quint32 number;
  in >> number;
  if (QDataStream::Ok != in.status ()) return; // no number to answer to

  forget_old_answers ();
  auto const key = sender + '#' + QString::number (number);
  auto const request = QByteArray::number (type) + ':' + body;
  auto const prior = answers_.constFind (key);
  if (prior != answers_.constEnd ())
    {
      if (prior->request != request)
        {
          client_->send_remote (Result, encode (number, type, Outcome::Refused
                                                , {"number-reused", "This request number was just used for a different command"}));
        }
      else if (!prior->result.isEmpty ()) // otherwise it is still to come
        {
          client_->send_remote (Result, prior->result);
        }
      return;
    }
  answers_.insert (key, Answer {request, QByteArray {}, clock_.elapsed ()});

  auto const refuse = [&] (QString const& code, QString const& reason) {
    answer (key, number, type, Outcome::Refused, {code, reason});
  };
  auto const string = [&] {
    QByteArray text;
    in >> text;
    return QString::fromUtf8 (text).trimmed ();
  };

  // read the fields
  Change change;
  change.key = key;
  change.number = number;
  change.type = type;
  bool first {false};
  quint32 rx {no_change};
  quint32 tx {no_change};
  switch (type)
    {
    case GetCapabilities: break;
    case SetFrequency: in >> change.frequency; break;
    case SetBand: change.band = string ().toLower (); break;
    case SetMode:
      change.mode = string ().toUpper ();
      change.submode = string ().toUpper ();
      break;
    case SetSlot: in >> first; break;
    case SetOffsets: in >> rx >> tx; break;
    default:
      refuse ("not-supported", "This version of " + app_name_ + " does not support this command");
      return;
    }
  if (QDataStream::Ok != in.status ())
    {
      refuse ("bad-message", "Fields are missing or unreadable");
      return;
    }

  if (GetCapabilities == type)
    {
      announce ();
      answer (key, number, type, Outcome::Done);
      return;
    }

  if (Change::None != change_.stage)
    {
      refuse ("busy", "A change of frequency, band or mode is still under way");
      return;
    }

  if (SetSlot == type || SetOffsets == type)
    {
      auto const problem = SetSlot == type ? window_->set_slot (first) : window_->set_offsets (rx, tx);
      answer (key, number, type, problem.code.isEmpty () ? Outcome::Done : Outcome::Refused, problem);
      return;
    }

  // frequency, band or mode: check everything before touching anything
  State s;
  if (!window_->read (s))
    {
      refuse ("busy", app_name_ + " is busy, try again");
      return;
    }
  Problem problem;
  if (!s.online)
    {
      problem = {"radio-offline", "The radio is not connected"};
    }
  else if (SetFrequency == type && (change.frequency < min_frequency || change.frequency > max_frequency))
    {
      problem = {"out-of-range", "The frequency must be from 100 kHz to 300 GHz"};
    }
  else if (SetBand == type)
    {
      problem = window_->check_band (change.band);
    }
  else if (SetMode == type)
    {
      problem = window_->check_mode (change.mode, change.submode);
    }
  if (!problem.code.isEmpty ())
    {
      refuse (problem.code, problem.reason);
      return;
    }
  begin_change (change);
}

// Changing frequency, band or mode: halt, wait until transmit has really
// stopped, make the change, then wait for the radio to report it.
// Nothing here ever turns transmit back on.
void RemoteControl::begin_change (Change const& change)
{
  change_ = change;
  change_.stage = Change::Halting;
  change_.timer.start ();
  note_stop ("change");
  window_->halt ();
  continue_change ();
}

void RemoteControl::continue_change ()
{
  State s;
  if (Change::None == change_.stage || !window_->read (s)) return;

  auto const elapsed = change_.timer.elapsed ();
  auto const dial = static_cast<quint64> (static_cast<qint64> (s.dial_frequency) - s.correction);
  if (!s.online)
    {
      finish_change (Outcome::Failed, {"radio-error", "The connection to the radio was lost"});
      return;
    }

  if (Change::Halting == change_.stage)
    {
      if (s.tx_enabled || s.on_air)
        {
          if (elapsed > radio_timeout)
            {
              finish_change (Outcome::Failed, {"still-transmitting", "Transmit did not stop, so nothing was changed"});
            }
          return;
        }
      if (!accepting_)
        {
          finish_change (Outcome::Refused, {"not-accepting", "\"Accept UDP requests\" was turned off"});
          return;
        }
      // just after launch the radio may not have said where it is, and
      // without that there is no telling whether it moves
      if (!dial_frequency_ && elapsed < find_dial_time) return;
      change_.before = dial_frequency_
        ? static_cast<quint64> (static_cast<qint64> (dial_frequency_) - s.correction) : 0;
      change_.stage = Change::Confirming;
      change_.timer.start ();
      change_.asked.start ();
      switch (change_.type)
        {
        case SetFrequency: change_.target = window_->set_frequency (change_.frequency); break;
        case SetBand: change_.target = window_->set_band (change_.band); break;
        default: change_.target = window_->set_mode (change_.mode, change_.submode); break;
        }
      return;
    }

  // some mode changes finish a little later
  if (elapsed < settle_time) return;
  bool const submode_done {change_.submode.isEmpty () || s.submode == change_.submode};
  if (!submode_done && !change_.submode_repeated)
    {
      change_.submode_repeated = true;
      window_->set_submode (change_.submode);
      return;
    }
  bool const mode_done {change_.mode.isEmpty () || (s.mode == change_.mode && submode_done)};

  // near enough counts only if the radio moved
  bool const arrived {s.confirmed
      && (dial == change_.target
          || (change_.before && dial != change_.before && difference (dial, change_.target) < coarsest_step))};
  if (arrived && mode_done)
    {
      finish_change (Outcome::Done);
    }
  else if (elapsed > radio_timeout)
    {
      if (!mode_done)
        {
          finish_change (Outcome::Failed, {"not-accepted", app_name_ + " did not accept that mode or submode"});
        }
      else
        {
          finish_change (Outcome::TimedOut, {"no-confirmation"
                , QString {"The radio did not confirm %1 Hz. It last reported %2 Hz"}
                    .arg (change_.target).arg (dial_frequency_)});
        }
    }
  else if (s.confirmed && !arrived && accepting_ && !s.tx_enabled && !s.on_air
           && (!change_.before || dial == change_.before) // nobody has tuned it since
           && change_.asked.elapsed () > ask_again_after
           && elapsed < radio_timeout - ask_again_after / 2)
    {
      // The radio says it hasn't moved. The TCI code drops a frequency
      // that comes while it is still busy with the last one.
      change_.asked.start ();
      window_->set_frequency (change_.target);
    }
}

void RemoteControl::finish_change (Outcome outcome, Problem const& problem)
{
  auto const change = change_;
  change_ = Change {};
  answer (change.key, change.number, change.type, outcome, problem);
}
