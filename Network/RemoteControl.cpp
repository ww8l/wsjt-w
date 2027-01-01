#include "RemoteControl.hpp"

#include <utility>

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
  quint32 const supported_commands[] = {RemoteControl::GetCapabilities};
}

RemoteControl::RemoteControl (MessageClient * client, QString const& app_name, QString const& app_version
                              , bool accepting, Probe probe, QObject * parent)
  : QObject {parent}
  , client_ {client}
  , app_name_ {app_name}
  , app_version_ {app_version}
  , accepting_ {accepting}
  , probe_ {std::move (probe)}
  , tx_on_ {false}
  , tx_enabled_ {false}
{
  clock_.start ();
  connect (client_, &MessageClient::remote_message, this, &RemoteControl::handle_message);
  connect (client_, &MessageClient::heartbeat_sent, this, &RemoteControl::announce);
  connect (&poll_timer_, &QTimer::timeout, this, [this] {send_state (false);});
  poll_timer_.start (poll_interval);

  // once the event loop is running and the main window is complete
  QTimer::singleShot (0, this, &RemoteControl::announce);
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
  if (!probe_ (s)) return;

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
  out << accepting_ << s.online << s.monitoring << s.dial_frequency
      << s.band.toUtf8 () << s.mode.toUtf8 () << s.submode.toUtf8 ()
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
      if (clock_.elapsed () - i->time > result_lifetime)
        {
          i = answers_.erase (i);
        }
      else
        {
          ++i;
        }
    }
}

// MessageClient only passes these on when "Accept UDP requests" is on
void RemoteControl::handle_message (quint32 type, QString const& id, QByteArray const& body, QString const& sender)
{
  if (!accepting_ || id != client_->id () || type < GetCapabilities) return;

  QDataStream in {body};
  quint32 number;
  in >> number;
  if (QDataStream::Ok != in.status ()) return; // no number to answer to

  auto const encode = [=] (Outcome outcome, QString const& code, QString const& reason) {
    QByteArray result;
    QDataStream out {&result, QIODevice::WriteOnly};
    out << number << type << static_cast<quint8> (outcome) << code.toUtf8 () << reason.toUtf8 ();
    return result;
  };

  forget_old_answers ();
  auto const key = sender + '#' + QString::number (number);
  auto const request = QByteArray::number (type) + ':' + body;
  auto const prior = answers_.constFind (key);
  if (prior != answers_.constEnd ())
    {
      client_->send_remote (Result, prior->request == request
                            ? prior->result
                            : encode (Outcome::Refused, "number-reused"
                                      , "This request number was just used for a different command"));
      return;
    }

  QByteArray result;
  switch (type)
    {
    case GetCapabilities:
      announce ();
      result = encode (Outcome::Done, QString {}, QString {});
      break;

    default:
      result = encode (Outcome::Refused, "not-supported", "This version of " + app_name_ + " does not support this command");
      break;
    }
  answers_.insert (key, Answer {request, result, clock_.elapsed ()});
  client_->send_remote (Result, result);
}
