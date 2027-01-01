#ifndef REMOTE_CONTROL_HPP__
#define REMOTE_CONTROL_HPP__

//
// RemoteControl - the messages WSJT-W adds to the WSJT-X UDP protocol
//
// The messages are described in PROTOCOL.md. This class builds and
// answers them. MessageClient carries them, and the main window
// supplies the state.
//

#include <functional>

#include <QObject>
#include <QString>
#include <QByteArray>
#include <QHash>
#include <QElapsedTimer>
#include <QTimer>

class MessageClient;

class RemoteControl final
  : public QObject
{
  Q_OBJECT

public:
  static quint32 constexpr protocol_version {1};
  static quint32 constexpr max_time_limit {600};    // seconds
  static quint32 constexpr keep_alive_timeout {30}; // seconds
  static qint64 constexpr result_lifetime {60000};  // milliseconds

  enum Message : quint32
    {
      // out
      Capabilities = 1000,
      Result,
      ControlState,

      // in
      GetCapabilities = 1100,
      SetFrequency,
      SetBand,
      SetMode,
      SetSlot,
      SetCQMessage,
      StartCQ,
      SetTxEnabled,
      SelectTxMessage,
      SetOffsets,
      KeepAlive,
    };

  enum class Outcome : quint8 {Done, Refused, Failed, TimedOut};

  // what the main window reports
  struct State
  {
    bool online {false};
    bool monitoring {false};
    quint64 dial_frequency {0};
    QString band;
    QString mode;
    QString submode;
    bool tx_first {false};
    bool cq_running {false};
    bool tx_enabled {false};
    bool transmitting {false};
    quint8 tx_message {0};
    QString cq_message;
    quint32 rx_offset {0};
    quint32 tx_offset {0};
  };

  // returns false if the state can't be read just now
  using Probe = std::function<bool (State&)>;

  RemoteControl (MessageClient *, QString const& app_name, QString const& app_version
                 , bool accepting, Probe, QObject * parent = nullptr);

  // "Accept UDP requests" has changed
  Q_SLOT void set_accepting (bool);

  // say why transmit is about to stop, the first reason given counts,
  // does nothing if transmit is already off
  void note_stop (QString const& reason);

  // mouse or key use of this widget is the operator stopping transmit
  void watch_operator (QObject * button);

private:
  struct Answer
  {
    QByteArray request;
    QByteArray result;
    qint64 time;
  };

  bool eventFilter (QObject *, QEvent *) override;
  void handle_message (quint32 type, QString const& id, QByteArray const& body, QString const& sender);
  void announce ();
  void send_capabilities ();
  void send_state (bool always);
  void forget_old_answers ();

  MessageClient * client_;
  QString app_name_;
  QString app_version_;
  bool accepting_;
  Probe probe_;
  QTimer poll_timer_;
  QElapsedTimer clock_;
  QHash<QString, Answer> answers_;
  QByteArray last_state_;
  bool tx_on_;
  bool tx_enabled_;
  QString pending_stop_;
  QString last_stop_;
};

#endif
