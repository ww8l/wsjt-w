#include "RemoteControl.hpp"

#include <time.h>

#include <QCoreApplication>
#include <QDataStream>
#include <QEvent>
#include <QIODevice>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QWidget>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

#include "MessageClient.hpp"

#include "moc_RemoteControl.cpp"

namespace
{
  int constexpr poll_interval {200}; // milliseconds
  int constexpr operator_time {1000}; // what follows mouse or key use within this is the operator's doing

  // the commands this version carries out
  quint32 const supported_commands[] =
    {
      RemoteControl::GetCapabilities,
      RemoteControl::SetFrequency,
      RemoteControl::SetBand,
      RemoteControl::SetMode,
      RemoteControl::SetSlot,
      RemoteControl::SetCQMessage,
      RemoteControl::StartCQ,
      RemoteControl::SetTxEnabled,
      RemoteControl::SelectTxMessage,
      RemoteControl::SetOffsets,
      RemoteControl::KeepAlive,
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

qint64 RemoteControl::Window::uptime () const
{
#if defined (Q_OS_WIN)
  return static_cast<qint64> (GetTickCount64 ());
#else
#if defined (Q_OS_MACOS)
  auto const clock = CLOCK_MONOTONIC_RAW;
#elif defined (CLOCK_BOOTTIME)
  auto const clock = CLOCK_BOOTTIME;
#else
  auto const clock = CLOCK_MONOTONIC;
#endif
  timespec t;
  clock_gettime (clock, &t);
  return static_cast<qint64> (t.tv_sec) * 1000 + t.tv_nsec / 1000000;
#endif
}

RemoteControl::RemoteControl (MessageClient * client, QString const& app_name, QString const& app_version
                              , bool accepting, Window * window, QObject * parent)
  : QObject {parent}
  , client_ {client}
  , app_name_ {app_name}
  , app_version_ {app_version}
  , accepting_ {accepting}
  , window_ {window}
  , operator_time_ {-operator_time}
  , starting_ {false}
  , stopping_ {false}
  , blocked_ {false}
  , dial_frequency_ {0}
  , tx_on_ {false}
  , tx_enabled_ {false}
{
  clock_.start ();
  connect (client_, &MessageClient::remote_message, this, &RemoteControl::handle_message);
  connect (client_, &MessageClient::heartbeat_sent, this, &RemoteControl::announce);
  // stock messages that can start transmitting. These run before the
  // main window acts on the message
  connect (client_, &MessageClient::reply, this, &RemoteControl::stock_start);
  connect (client_, &MessageClient::free_text, this, [this] (QString const&, bool send) {
      if (send) stock_start ();
    });
  connect (client_, &MessageClient::halt_tx, this, [this] {
      QTimer::singleShot (0, this, [this] {
          send_state (false);
          if (!tx_on_) end_permission (false);
        });
    });
  QCoreApplication::instance ()->installEventFilter (this);
  connect (&poll_timer_, &QTimer::timeout, this, [this] {
      enforce ();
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
  enforce ();
  announce ();
}

void RemoteControl::note_stop (QString const& reason)
{
  // look now, transmit may have started since the last poll
  State s;
  observe (s);
  if (tx_on_ && pending_stop_.isEmpty ())
    {
      pending_stop_ = reason;
    }
}

void RemoteControl::radio_failed (QString const& reason)
{
  note_stop ("radio-error");
  end_permission (false);
  if (Change::None != change_.stage)
    {
      finish_change (Outcome::Failed, {"radio-error", reason});
    }
}

void RemoteControl::watch_operator (QObject * button)
{
  buttons_ << button;
}

bool RemoteControl::operator_active () const
{
  return window_->uptime () - operator_time_ < operator_time;
}

bool RemoteControl::blocks_start () const
{
  return (blocked_ || Change::None != change_.stage) && !starting_ && !operator_active ();
}

// Starts the countdown, or starts it again. Stock programs don't know
// about KeepAlive, so they need it only if they have sent one.
void RemoteControl::permit (quint32 seconds, QString const& sender, bool stock)
{
  auto const now = window_->uptime ();
  auto const heard = keep_alives_.constFind (sender);
  bool const keeps_in_touch {heard != keep_alives_.constEnd ()
      && now - *heard < keep_alive_timeout * 1000};
  if (!stock || keeps_in_touch)
    {
      permission_.keep_alive = true;
      permission_.sender = sender;
      permission_.contact = stock ? *heard : now;
    }
  // otherwise whoever must keep in touch already still has to
  permission_.active = true;
  permission_.ends = now + seconds * 1000ll;
  stopping_ = false;
  blocked_ = false;
}

void RemoteControl::end_permission (bool block)
{
  if (block || (permission_.active && permission_.keep_alive)) blocked_ = true;
  permission_ = Permission {};
}

void RemoteControl::stop (QString const& reason)
{
  note_stop (reason);
  if (!permission_.active) return; // the operator has just taken over
  end_permission (true);
  State s;
  if (!window_->read (s) || s.tx_enabled || s.transmitting)
    {
      stopping_ = true;
      window_->halt ();
    }
}

// This is what makes transmit stop when nobody tells it to.
void RemoteControl::enforce ()
{
  if (permission_.active)
    {
      auto const now = window_->uptime ();
      if (now >= permission_.ends)
        {
          stop ("time-limit");
        }
      else if (permission_.keep_alive && now - permission_.contact >= keep_alive_timeout * 1000)
        {
          stop ("lost-contact");
        }
      else if (!accepting_)
        {
          stop ("permission-off"); // or nobody could halt it remotely
        }
    }
  else if (stopping_)
    {
      State s;
      observe (s);
      if (stopping_) window_->halt ();
    }
}

void RemoteControl::stock_start ()
{
  if (Change::None != change_.stage) return; // not during a change
  State s;
  observe (s);
  starting_ = true;
  auto const sender = client_->sender ();
  QTimer::singleShot (0, this, [this, sender] {
      State s;
      bool const on {observe (s) && s.tx_enabled};
      starting_ = false;
      if (on)
        {
          permit (max_time_limit, sender, true);
          send_state (false);
        }
    });
}

RemoteControl::Problem RemoteControl::start (quint32 type, quint32 seconds, QString const& sender)
{
  if (!seconds || seconds > max_time_limit)
    {
      return {"out-of-range", QString {"The time limit must be from 1 to %1 seconds"}.arg (max_time_limit)};
    }
  State s;
  if (!observe (s)) return {"busy", app_name_ + " is busy, try again"};
  if (!s.online) return {"radio-offline", "The radio is not connected"};
  starting_ = true;
  auto const problem = StartCQ == type ? window_->start_cq () : window_->enable_tx ();
  observe (s);
  starting_ = false;
  if (problem.code.isEmpty ()) permit (seconds, sender, false);
  return problem;
}

bool RemoteControl::eventFilter (QObject * object, QEvent * event)
{
  switch (event->type ())
    {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    case QEvent::MouseButtonDblClick:
    case QEvent::KeyPress:
    case QEvent::KeyRelease:
      if (event->spontaneous ()) operator_time_ = window_->uptime ();
      break;
    default:
      return false;
    }
  if (!buttons_.contains (object)) return false;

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
  if (!tx_on_) end_permission (false);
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

// notices transmit starting and stopping
bool RemoteControl::observe (State& s)
{
  if (!window_->read (s)) return false;

  // until the radio answers, what it last said still stands
  if (s.confirmed) dial_frequency_ = s.dial_frequency;

  bool const tx_on {s.tx_enabled || s.transmitting};
  if ((tx_on && !tx_on_) || (s.tx_enabled && !tx_enabled_))
    {
      // started, or enabled again while the last message was ending
      pending_stop_.clear ();
      if (!starting_ && operator_active ())
        {
          // the operator's own, so our limits no longer apply
          permission_ = Permission {};
          stopping_ = false;
          blocked_ = false;
        }
    }
  else if (!tx_on && tx_on_)
    {
      last_stop_ = pending_stop_.isEmpty () ? QString {"program"} : pending_stop_;
      pending_stop_.clear ();
      // If WSJT-X stopped by itself it may start again by itself, so the
      // countdown goes on
      if ("program" != last_stop_) end_permission (false);
    }
  if (!tx_on) stopping_ = false;
  tx_on_ = tx_on;
  tx_enabled_ = s.tx_enabled;
  return true;
}

void RemoteControl::send_state (bool always)
{
  State s;
  if (!observe (s)) return;

  quint32 permission_left {0};
  if (permission_.active)
    {
      permission_left = static_cast<quint32> (qMax (0ll, permission_.ends - window_->uptime () + 999) / 1000);
    }
  QByteArray body;
  QDataStream out {&body, QIODevice::WriteOnly};
  out << accepting_ << s.online << s.monitoring << dial_frequency_
      << (dial_frequency_ ? window_->band_of (dial_frequency_) : QString {}).toUtf8 () << s.mode.toUtf8 () << s.submode.toUtf8 ()
      << s.tx_first << s.cq_running << s.tx_enabled << s.transmitting
      << s.tx_message << s.cq_message.toUtf8 () << s.rx_offset << s.tx_offset
      << permission_left << last_stop_.toUtf8 ();
  // the seconds going by are not a change
  QByteArray compare {body};
  compare.replace (body.size () - last_stop_.toUtf8 ().size () - 8, 4, QByteArray::number (permission_.ends));
  if (always || compare != last_state_)
    {
      last_state_ = compare;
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
  bool on {false};              // or first
  quint32 seconds {0};
  quint8 selected {0};
  QString cq;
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
    case SetSlot: in >> on; break;
    case SetCQMessage: cq = string ().toUpper ().simplified (); break;
    case StartCQ: in >> seconds; break;
    case SetTxEnabled:
      in >> on;
      if (on) in >> seconds;    // nothing should get in the way of off
      break;
    case SelectTxMessage: in >> selected; break;
    case KeepAlive: break;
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

  if (KeepAlive == type)
    {
      auto const now = window_->uptime ();
      for (auto i = keep_alives_.begin (); i != keep_alives_.end ();)
        {
          if (now - *i >= keep_alive_timeout * 1000) i = keep_alives_.erase (i);
          else ++i;
        }
      keep_alives_[sender] = now;
      if (sender == permission_.sender) permission_.contact = now;
      answer (key, number, type, Outcome::Done);
      return;
    }

  if (SetTxEnabled == type && !on)
    {
      note_stop ("halt-command");
      window_->disable_tx ();
      send_state (false);
      if (!tx_on_) end_permission (false);
      answer (key, number, type, Outcome::Done);
      return;
    }

  if (Change::None != change_.stage)
    {
      refuse ("busy", "A change of frequency, band or mode is still under way");
      return;
    }

  if (type > SetMode)
    {
      Problem problem;
      switch (type)
        {
        case SetSlot: problem = window_->set_slot (on); break;
        case SetCQMessage: problem = window_->set_cq_message (cq); break;
        case SelectTxMessage:
          if (selected < 1 || selected > 6) problem = {"out-of-range", "The message must be from 1 to 6"};
          else problem = window_->select_tx_message (selected);
          break;
        case SetOffsets: problem = window_->set_offsets (rx, tx); break;
        default: problem = start (type, seconds, sender); break;
        }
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
  stopping_ = tx_on_;
  end_permission (true);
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
