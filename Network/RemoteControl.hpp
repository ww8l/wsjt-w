#ifndef REMOTE_CONTROL_HPP__
#define REMOTE_CONTROL_HPP__

//
// RemoteControl - the messages WSJT-W adds to the WSJT-X UDP protocol
//
// The messages are described in PROTOCOL.md. This class builds and
// answers them. MessageClient carries them, and the main window, seen
// through RemoteControl::Window, supplies the state and makes the
// changes.
//

#include <QObject>
#include <QString>
#include <QByteArray>
#include <QHash>
#include <QElapsedTimer>
#include <QScopedPointer>
#include <QTimer>

class MessageClient;
class QDataStream;

class RemoteControl final
  : public QObject
{
  Q_OBJECT

public:
  static quint32 constexpr protocol_version {1};
  static quint32 constexpr max_time_limit {600};    // seconds
  static quint32 constexpr keep_alive_timeout {30}; // seconds
  static quint32 constexpr no_change {0xffffffffu};
  static qint64 constexpr result_lifetime {60000};  // milliseconds
  static qint64 constexpr radio_timeout {5000};     // milliseconds
  static qint64 constexpr settle_time {300};        // milliseconds
  static qint64 constexpr ask_again_after {1500};   // milliseconds
  static qint64 constexpr find_dial_time {2500};    // milliseconds
  static quint64 constexpr min_frequency {100000};  // Hz
  static quint64 constexpr max_frequency {300000000000ull};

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

    // not sent
    bool confirmed {false};     // the radio itself gave dial_frequency
    qint64 correction {0};      // Doppler, already in dial_frequency
    bool on_air {false};        // or keyed, or about to be
  };

  // why something can't be done, empty if it can
  struct Problem
  {
    QString code;
    QString reason;
  };

  // the main window, as we see it
  class Window
  {
  public:
    virtual ~Window () = default;

    // returns false if the state can't be read just now
    virtual bool read (State&) = 0;
    // the name of the band that holds this frequency
    virtual QString band_of (quint64) = 0;
    virtual void halt () = 0;

    // these checks must not change anything
    virtual Problem check_band (QString const& band) = 0;
    virtual Problem check_mode (QString const& mode, QString const& submode) = 0;

    // these return the dial frequency to wait for
    virtual quint64 set_frequency (quint64) = 0;
    virtual quint64 set_band (QString const& band) = 0;
    virtual quint64 set_mode (QString const& mode, QString const& submode) = 0;
    virtual void set_submode (QString const&) = 0;

    // these change nothing if they return a problem
    virtual Problem set_slot (bool first) = 0;
    virtual Problem set_offsets (quint32 rx, quint32 tx) = 0;
  };

  // takes ownership of the Window
  RemoteControl (MessageClient *, QString const& app_name, QString const& app_version
                 , bool accepting, Window *, QObject * parent = nullptr);
  ~RemoteControl ();

  // "Accept UDP requests" has changed
  Q_SLOT void set_accepting (bool);

  // say why transmit is about to stop, the first reason given counts,
  // does nothing if transmit is already off
  void note_stop (QString const& reason);

  // the connection to the radio has failed
  void radio_failed (QString const& reason);

  // mouse or key use of this widget is the operator stopping transmit
  void watch_operator (QObject * button);

private:
  struct Answer
  {
    QByteArray request;
    QByteArray result;          // empty until there is one
    qint64 time;
  };

  // a change of frequency, band or mode that is under way
  struct Change
  {
    enum Stage {None, Halting, Confirming} stage {None};
    QString key;                // into answers_
    quint32 number {0};
    quint32 type {0};
    quint64 frequency {0};
    QString band;
    QString mode;
    QString submode;
    quint64 target {0};         // dial frequency
    quint64 before {0};
    bool submode_repeated {false};
    QElapsedTimer timer;        // since this stage began
    QElapsedTimer asked;        // since the radio was last told
  };

  bool eventFilter (QObject *, QEvent *) override;
  void handle_message (quint32 type, QString const& id, QByteArray const& body, QString const& sender);
  void begin_change (Change const&);
  void continue_change ();
  void finish_change (Outcome, Problem const& = Problem {});
  void answer (QString const& key, quint32 number, quint32 type, Outcome, Problem const& = Problem {});
  void announce ();
  void send_capabilities ();
  void send_state (bool always);
  void forget_old_answers ();

  MessageClient * client_;
  QString app_name_;
  QString app_version_;
  bool accepting_;
  QScopedPointer<Window> window_;
  QTimer poll_timer_;
  QElapsedTimer clock_;
  QHash<QString, Answer> answers_;
  Change change_;
  QByteArray last_state_;
  quint64 dial_frequency_;      // the last one the radio confirmed
  bool tx_on_;
  bool tx_enabled_;
  QString pending_stop_;
  QString last_stop_;
};

#endif
