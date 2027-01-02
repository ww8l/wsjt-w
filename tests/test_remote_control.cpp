// The added UDP messages, over a real loopback socket. No radio, no window.

#include <QtTest>
#include <QDataStream>
#include <QHostAddress>
#include <QTimer>
#include <QUdpSocket>
#include <QWidget>

#include "Network/MessageClient.hpp"
#include "Network/NetworkMessage.hpp"
#include "Network/RemoteControl.hpp"

namespace
{
  QString const id {"WSJT-W - unit"};

  struct Message
  {
    quint32 type;
    QByteArray body;
  };

  using State = RemoteControl::State;
  using Problem = RemoteControl::Problem;

  // a window with a radio that answers when the test says so
  struct FakeWindow final
    : public RemoteControl::Window
  {
    State s;
    QStringList calls;
    bool stops {true};          // transmit stops when told to
    bool answers {true};        // the radio moves, and says so
    bool keeps_submode {true};
    quint64 step {1};           // Hz, what the radio rounds to
    int drops {0};              // commands that get lost on the way

    bool readable {true};
    bool read (State& state) override {state = s; return readable;}
    QString band_of (quint64 f) override {return f / 1000000 == 14 ? "20m" : f / 1000000 == 7 ? "40m" : "";}
    qint64 skipped {0};         // milliseconds, to test long limits quickly
    bool can_start {true};
    RemoteControl * remote {nullptr};

    qint64 uptime () const override {return Window::uptime () + skipped;}
    void disable_tx () override
    {
      calls << "disable";
      s.tx_enabled = false;     // what is being sent goes on
    }
    Problem set_cq_message (QString const& text) override
    {
      if (!text.startsWith ("CQ ")) return {"bad-value", "no"};
      s.cq_message = text;
      return {};
    }
    Problem start_cq () override {s.tx_message = 6; return enable_tx ();}
    Problem enable_tx () override
    {
      if (!can_start) return {"not-available", "no"};
      turn_on ();
      return {};
    }
    Problem select_tx_message (quint8 n) override {s.tx_message = n; return {};}
    // as MainWindow::auto_tx_mode does
    void turn_on ()
    {
      if (remote->blocks_start ()) return;
      s.tx_enabled = s.transmitting = s.on_air = true;
    }
    void halt () override
    {
      calls << "halt";
      if (stops) s.tx_enabled = s.transmitting = s.on_air = false;
    }
    Problem check_band (QString const& band) override
    {
      return "40m" == band ? Problem {} : Problem {"no-frequency", "none"};
    }
    Problem check_mode (QString const& mode, QString const&) override
    {
      return "FT8" == mode || "JT65" == mode ? Problem {} : Problem {"bad-value", "no"};
    }
    quint64 set_frequency (quint64 f) override
    {
      calls << "frequency";
      // like WSJT-X, show what was asked for before the radio answers
      if (f != s.dial_frequency)
        {
          auto const before = s.dial_frequency;
          bool const arrives {answers && drops-- <= 0};
          s.dial_frequency = f;
          s.confirmed = false;
          QTimer::singleShot (400, [=] {
              s.dial_frequency = arrives ? f / step * step : before;
              s.confirmed = true;
            });
        }
      return f;
    }
    quint64 set_band (QString const&) override {return set_frequency (7074000);}
    quint64 set_mode (QString const& mode, QString const& submode) override
    {
      calls << "mode";
      s.mode = mode;
      if (keeps_submode) s.submode = submode;
      return s.dial_frequency;
    }
    void set_submode (QString const& submode) override
    {
      calls << "submode";
      s.submode = submode;
    }
    Problem set_slot (bool first) override {s.tx_first = first; return {};}
    Problem set_offsets (quint32 rx, quint32 tx) override
    {
      if (RemoteControl::no_change != tx && tx > 5000) return {"out-of-range", "no"};
      if (RemoteControl::no_change != rx) s.rx_offset = rx;
      if (RemoteControl::no_change != tx) s.tx_offset = tx;
      return {};
    }
  };
}

class TestRemoteControl
  : public QObject
{
  Q_OBJECT

  QScopedPointer<QUdpSocket> server_;
  QScopedPointer<MessageClient> client_;
  QScopedPointer<RemoteControl> remote_;
  FakeWindow * window_ {nullptr}; // owned by remote_
  quint16 client_port_ {0};
  QList<Message> received_;

  void receive ()
  {
    while (server_->hasPendingDatagrams ())
      {
        QByteArray datagram;
        datagram.resize (server_->pendingDatagramSize ());
        server_->readDatagram (datagram.data (), datagram.size (), nullptr, &client_port_);
        QDataStream in {datagram};
        quint32 magic, schema, type;
        QByteArray from;
        in >> magic >> schema >> type >> from;
        QCOMPARE (magic, quint32 {0xadbccbda});
        QCOMPARE (QString::fromUtf8 (from), id);
        received_ << Message {type, in.device ()->readAll ()};
      }
  }

  int count (quint32 type) const
  {
    return std::count_if (received_.begin (), received_.end (), [=] (Message const& m) {return type == m.type;});
  }

  QByteArray last (quint32 type) const
  {
    for (auto i = received_.size (); i--;)
      {
        if (type == received_[i].type) return received_[i].body;
      }
    return {};
  }

  void settle (int ms = 300)
  {
    QTest::qWait (ms);
    receive ();
  }

  void send (quint32 type, QByteArray const& body, QString const& to = id)
  {
    QByteArray message;
    QDataStream out {&message, QIODevice::WriteOnly};
    out << quint32 {0xadbccbda} << quint32 {3} << type << to.toUtf8 ();
    out.writeRawData (body.constData (), body.size ());
    server_->writeDatagram (message, QHostAddress::LocalHost, client_port_);
  }

  static QByteArray number (quint32 n, QByteArray const& rest = {})
  {
    QByteArray body;
    QDataStream out {&body, QIODevice::WriteOnly};
    out << n;
    return body + rest;
  }

  struct Result
  {
    quint32 number {0};
    quint32 type {0};
    quint8 outcome {255};
    QByteArray code;
  };

  Result result () const
  {
    Result r;
    QDataStream in {last (RemoteControl::Result)};
    in >> r.number >> r.type >> r.outcome >> r.code;
    return r;
  }

  quint64 dial () const
  {
    QDataStream in {last (RemoteControl::ControlState)};
    bool b;
    quint64 f;
    in >> b >> b >> b >> f;
    return f;
  }

  static QByteArray u64 (quint64 f)
  {
    QByteArray body;
    QDataStream out {&body, QIODevice::WriteOnly};
    out << f;
    return body;
  }

  static QByteArray u32 (quint32 a, quint32 b)
  {
    QByteArray body;
    QDataStream out {&body, QIODevice::WriteOnly};
    out << a << b;
    return body;
  }

  static QByteArray text (QByteArray const& a)
  {
    QByteArray body;
    QDataStream out {&body, QIODevice::WriteOnly};
    out << a;
    return body;
  }

  QByteArray stop_reason () const
  {
    QDataStream in {last (RemoteControl::ControlState)};
    bool b;
    quint8 selected;
    quint32 n;
    quint64 f;
    QByteArray text;
    in >> b >> b >> b >> f >> text >> text >> text >> b >> b >> b >> b
       >> selected >> text >> n >> n >> n >> text;
    return QDataStream::Ok == in.status () && in.atEnd () ? text : QByteArray {"bad message"};
  }

  void start (bool accepting, bool dial_known = true)
  {
    window_ = new FakeWindow;
    window_->s.mode = "FT8";
    window_->s.tx_message = 6;
    window_->s.online = true;
    window_->s.confirmed = dial_known;
    window_->s.dial_frequency = dial_known ? 14074000 : 0;
    received_.clear ();
    server_.reset (new QUdpSocket);
    QVERIFY2 (server_->bind (QHostAddress::LocalHost), qPrintable (server_->errorString ()));
    client_.reset (new MessageClient {id, "0.1.0", "test", "127.0.0.1", server_->localPort (), {}, 1});
    client_->enable (accepting);
    remote_.reset (new RemoteControl {client_.data (), "WSJT-W", "0.1.0", accepting, window_});
    window_->remote = remote_.data ();
    settle ();
    QVERIFY (client_port_);
  }

  bool on () const {return window_->s.tx_enabled || window_->s.transmitting;}

  quint32 left () const
  {
    auto const body = last (RemoteControl::ControlState);
    quint32 n;
    QDataStream in {body.mid (body.size () - stop_reason ().size () - 8)};
    in >> n;
    return n;
  }

  // a stock message, which has no request number
  void reply ()
  {
    QByteArray body;
    QDataStream out {&body, QIODevice::WriteOnly};
    out << QTime {12, 0} << qint32 {-10} << 0.1 << quint32 {1000} << QByteArray {"~"} << QByteArray {"CQ K1ABC FN42"}
        << false << quint8 {0};
    send (4, body);
  }

  void start_cq (quint32 n, quint32 seconds)
  {
    send (RemoteControl::StartCQ, number (n, number (seconds)));
    settle (100);
    QCOMPARE (result ().number, n);
    QCOMPARE (result ().outcome, quint8 {0});
    QVERIFY (on ());
  }

  void keep_in_touch (quint32 n)
  {
    send (RemoteControl::KeepAlive, number (n));
    settle (50);
  }

private Q_SLOTS:
  void cleanup ()
  {
    remote_.reset ();
    client_.reset ();
    server_.reset ();
  }

  void announcesItself ()
  {
    start (true);
    QCOMPARE (received_.first ().type, quint32 (NetworkMessage::Heartbeat));
    QCOMPARE (count (RemoteControl::Capabilities), 1);
    QCOMPARE (count (RemoteControl::ControlState), 1);

    QDataStream in {last (RemoteControl::Capabilities)};
    quint32 protocol, limit, timeout, commands;
    QByteArray name, version;
    bool accepting;
    in >> protocol >> name >> version >> accepting >> limit >> timeout >> commands;
    QCOMPARE (protocol, 1u);
    QCOMPARE (name, QByteArray {"WSJT-W"});
    QCOMPARE (version, QByteArray {"0.1.0"});
    QVERIFY (accepting);
    QCOMPARE (limit, 600u);
    QCOMPARE (timeout, 30u);
    QCOMPARE (commands, 11u);
    for (quint32 expected = 1100; expected <= 1110; ++expected)
      {
        quint32 command;
        in >> command;
        QCOMPARE (command, expected);
      }
    QVERIFY (in.atEnd ());
  }

  void answersGetCapabilities ()
  {
    start (true);
    send (RemoteControl::GetCapabilities, number (42));
    settle ();
    QCOMPARE (count (RemoteControl::Capabilities), 2);
    QCOMPARE (count (RemoteControl::ControlState), 2);
    QCOMPARE (count (RemoteControl::Result), 1);
    QCOMPARE (result ().number, 42u);
    QCOMPARE (result ().type, 1100u);
    QCOMPARE (result ().outcome, quint8 {0});
  }

  void ignoresEverythingWithoutPermission ()
  {
    start (false);
    received_.clear ();
    for (quint32 type = 1100; type <= 1110; ++type) send (type, number (type));
    settle ();
    QCOMPARE (received_.size (), 0);

    // and says so when permission changes
    client_->enable (true);
    remote_->set_accepting (true);
    settle ();
    QCOMPARE (count (RemoteControl::Capabilities), 1);
    send (RemoteControl::GetCapabilities, number (1));
    settle ();
    QCOMPARE (count (RemoteControl::Result), 1);
  }

  void ignoresOtherIdsAndStrayTypes ()
  {
    start (true);
    received_.clear ();
    send (RemoteControl::GetCapabilities, number (1), "WSJT-W");
    send (RemoteControl::GetCapabilities, number (1), "");
    send (RemoteControl::GetCapabilities, {});     // no request number
    send (RemoteControl::GetCapabilities, "abc");  // part of one
    send (RemoteControl::Capabilities, number (1)); // an outgoing type
    send (999, number (1));
    send (1200, number (1));
    send (0xffffffff, number (1));
    settle ();
    QCOMPARE (received_.size (), 0);
  }

  void refusesUnsupportedCommands ()
  {
    start (true);
    for (quint32 type : {1111u, 1150u, 1199u})
      {
        send (type, number (type));
        for (int i {0}; i < 100 && result ().number != type; ++i) settle (30);
        QCOMPARE (result ().number, type);
        QCOMPARE (result ().type, type);
        QCOMPARE (result ().outcome, quint8 {1});
        QCOMPARE (result ().code, QByteArray {"not-supported"});
      }
    QCOMPARE (count (RemoteControl::Result), 3);
  }

  void repeatsTheResultNotTheAction ()
  {
    start (true);
    received_.clear ();
    send (RemoteControl::GetCapabilities, number (7));
    settle ();
    send (RemoteControl::GetCapabilities, number (7));
    settle ();
    QCOMPARE (count (RemoteControl::Capabilities), 1);
    QCOMPARE (count (RemoteControl::Result), 2);
    QCOMPARE (received_.last ().body, received_[2].body);

    send (RemoteControl::SetBand, number (7));
    settle ();
    QCOMPARE (result ().outcome, quint8 {1});
    QCOMPARE (result ().code, QByteArray {"number-reused"});
  }

  void sendsStateOnlyWhenItChanges ()
  {
    start (true);
    received_.clear ();
    settle (700);
    QCOMPARE (received_.size (), 0);
    window_->s.tx_first = true;
    settle (500);
    QCOMPARE (count (RemoteControl::ControlState), 1);
  }

  void saysWhyTransmitStopped ()
  {
    start (true);
    QCOMPARE (stop_reason (), QByteArray {});
    remote_->note_stop ("watchdog"); // transmit is off, so not a stop

    window_->s.tx_enabled = true;
    settle ();
    window_->s.tx_enabled = false;
    settle ();
    QCOMPARE (stop_reason (), QByteArray {"program"});

    window_->s.tx_enabled = window_->s.transmitting = true; // since the last poll
    remote_->note_stop ("halt-command");
    remote_->note_stop ("operator");                // the first one counts
    window_->s.tx_enabled = false;
    settle ();
    QCOMPARE (stop_reason (), QByteArray {"program"}); // still on the air
    window_->s.transmitting = false;
    settle ();
    QCOMPARE (stop_reason (), QByteArray {"halt-command"});
  }

  void noticesTheOperator ()
  {
    start (true);
    QWidget button;
    button.resize (50, 20);
    remote_->watch_operator (&button);
    window_->s.tx_enabled = true;
    settle ();
    QTest::mouseClick (&button, Qt::LeftButton);
    window_->s.tx_enabled = false;
    settle ();
    QCOMPARE (stop_reason (), QByteArray {"operator"});
  }

  // ---- transmit permission ----

  void stopsAtTheTimeLimit ()
  {
    start (true);
    start_cq (1, 600);
    QCOMPARE (left (), 600u);
    for (quint32 n {2}; n < 31; ++n) // KeepAlive doesn't extend it
      {
        window_->skipped += 20000;
        keep_in_touch (n);
        QVERIFY (on ());
      }
    window_->skipped += 15000;
    settle ();
    QVERIFY (on ());
    window_->skipped += 5000;
    settle ();
    QVERIFY (!on ());
    QCOMPARE (stop_reason (), QByteArray {"time-limit"});
    QCOMPARE (left (), 0u);
  }

  void stopsWhenContactIsLost ()
  {
    start (true);
    start_cq (1, 600);
    window_->skipped += 25000;
    keep_in_touch (2);
    window_->skipped += 25000;
    send (RemoteControl::KeepAlive, number (2)); // a repeat is not news
    settle ();
    QVERIFY (on ());
    window_->skipped += 5000;
    settle ();
    QVERIFY (!on ());
    QCOMPARE (stop_reason (), QByteArray {"lost-contact"});
  }

  void listensOnlyToWhoeverStartedIt ()
  {
    start (true);
    start_cq (1, 600);
    QUdpSocket other;
    QByteArray message;
    QDataStream out {&message, QIODevice::WriteOnly};
    out << quint32 {0xadbccbda} << quint32 {3} << quint32 {RemoteControl::KeepAlive} << id.toUtf8 () << quint32 {1};
    window_->skipped += 29000;
    other.writeDatagram (message, QHostAddress::LocalHost, client_port_);
    settle (100);
    window_->skipped += 1000;
    settle ();
    QCOMPARE (stop_reason (), QByteArray {"lost-contact"});
  }

  void aNewCommandRestartsTheClock ()
  {
    start (true);
    start_cq (1, 20);
    window_->skipped += 15000;
    send (RemoteControl::SetTxEnabled, number (2, "\1" + number (20)));
    settle ();
    window_->skipped += 15000;
    settle ();
    QVERIFY (on ());
    QVERIFY (!window_->calls.contains ("halt")); // never interrupted
    window_->skipped += 5000;
    settle ();
    QCOMPARE (stop_reason (), QByteArray {"time-limit"});
  }

  void keepsHaltingUntilItStops ()
  {
    start (true);
    start_cq (1, 10);
    window_->stops = false;
    window_->skipped += 10000;
    settle (900);
    QVERIFY (window_->calls.count ("halt") >= 3);
    window_->stops = true;
    settle ();
    QVERIFY (!on ());
    auto const halts = window_->calls.size ();
    settle (500);
    QCOMPARE (window_->calls.size (), halts);
  }

  void stopsWithoutBeingAbleToReadTheWindow ()
  {
    start (true);
    start_cq (1, 10);
    window_->readable = false;
    window_->skipped += 10000;
    settle ();
    QVERIFY (!on ());
  }

  void stopsWhenPermissionIsTurnedOff ()
  {
    start (true);
    start_cq (1, 600);
    remote_->set_accepting (false);
    settle (50);
    QVERIFY (!on ());
    QCOMPARE (stop_reason (), QByteArray {"permission-off"});
  }

  void staysOffUntilToldAgain_data ()
  {
    QTest::addColumn<QString> ("how");
    for (auto how : {"time-limit", "lost-contact", "halt-command", "change", "radio-error", "permission-off"}) QTest::newRow (how) << how;
  }

  // WSJT-X's own "Wait and Reply" mustn't undo any of our stops
  void staysOffUntilToldAgain ()
  {
    QFETCH (QString, how);
    start (true);
    start_cq (1, 25);
    if ("time-limit" == how) window_->skipped += 25000;
    if ("lost-contact" == how)
      {
        start_cq (2, 600);
        window_->skipped += 30000;
      }
    if ("halt-command" == how)
      {
        connect (client_.data (), &MessageClient::halt_tx, [this] {remote_->note_stop ("halt-command"); window_->halt ();});
        send (8, QByteArray (1, 0));
      }
    if ("change" == how) send (RemoteControl::SetBand, number (3, text ("40m")));
    if ("radio-error" == how) {remote_->radio_failed ("x"); window_->halt ();}
    if ("permission-off" == how) remote_->set_accepting (false);
    settle (1000);
    QVERIFY (!on ());
    QCOMPARE (stop_reason (), how.toLatin1 ());
    QCOMPARE (left (), 0u);

    window_->turn_on ();        // as WSJT-X would by itself
    QVERIFY (!on ());

    remote_->set_accepting (true);
    start_cq (9, 60);           // but a new command works
  }

  void lastsThroughWsjtxStoppingAndStarting ()
  {
    start (true);
    start_cq (1, 25);
    window_->s.tx_enabled = window_->s.transmitting = window_->s.on_air = false; // end of a contact
    settle ();
    QCOMPARE (stop_reason (), QByteArray {"program"});
    window_->turn_on ();        // the other station calls again
    QVERIFY (on ());
    window_->skipped += 25000;
    settle ();
    QCOMPARE (stop_reason (), QByteArray {"time-limit"});
  }

  void leavesTheOperatorAlone ()
  {
    start (true);
    start_cq (1, 25);
    window_->halt ();
    settle ();
    QWidget button;
    button.resize (50, 20);
    QTest::mouseClick (&button, Qt::LeftButton);
    window_->turn_on ();
    settle ();
    QVERIFY (on ());
    QCOMPARE (left (), 0u);
    window_->skipped += 700000;
    settle ();
    QVERIFY (on ());
  }

  void turnsOffAfterTheMessage ()
  {
    start (true);
    start_cq (1, 25);
    send (RemoteControl::SetTxEnabled, number (2, QByteArray (1, 0))); // needs no limit
    settle ();
    QCOMPARE (result ().outcome, quint8 {0});
    QVERIFY (!window_->s.tx_enabled && window_->s.transmitting);
    window_->skipped += 25000;  // the limit still counts
    settle ();
    QVERIFY (!on ());
    QCOMPARE (stop_reason (), QByteArray {"halt-command"});
  }

  void limitsStockReplies_data ()
  {
    QTest::addColumn<bool> ("in_touch");
    QTest::newRow ("stock program") << false;
    QTest::newRow ("sends KeepAlive") << true;
  }

  void limitsStockReplies ()
  {
    QFETCH (bool, in_touch);
    start (true);
    connect (client_.data (), &MessageClient::reply, [this] {window_->turn_on ();});
    if (in_touch) keep_in_touch (1);
    reply ();
    settle ();
    QVERIFY (on ());
    QCOMPARE (left (), 600u);
    window_->skipped += 31000;
    settle ();
    QCOMPARE (on (), !in_touch);
    window_->skipped += 569000;
    settle ();
    QVERIFY (!on ());
    QCOMPARE (stop_reason (), QByteArray {in_touch ? "lost-contact" : "time-limit"});
  }

  void startsNothingDuringAChange ()
  {
    start (true);
    connect (client_.data (), &MessageClient::reply, [this] {window_->turn_on ();});
    send (RemoteControl::SetBand, number (1, text ("40m")));
    settle (100);
    reply ();
    send (RemoteControl::StartCQ, number (2, number (60)));
    settle (100);
    QVERIFY (!on ());
    QCOMPARE (result ().code, QByteArray {"busy"});
  }

  void refusesToStartWhenItCant ()
  {
    start (true);
    window_->can_start = false;
    send (RemoteControl::StartCQ, number (1, number (60)));
    settle (100);
    QCOMPARE (result ().code, QByteArray {"not-available"});
    QCOMPARE (left (), 0u);
    window_->can_start = true;
    window_->s.online = false;
    send (RemoteControl::SetTxEnabled, number (2, "\1" + number (60)));
    settle (100);
    QCOMPARE (result ().code, QByteArray {"radio-offline"});
    QVERIFY (!on ());
  }

  void doesntSendStateForTheCountdown ()
  {
    start (true);
    start_cq (1, 600);
    received_.clear ();
    settle (2300);
    QCOMPARE (count (RemoteControl::ControlState), 0);
  }

  void setsFrequencyWhenTheRadioSaysSo ()
  {
    start (true);
    send (RemoteControl::SetFrequency, number (1, u64 (14080000)));
    settle (200);
    QCOMPARE (count (RemoteControl::Result), 0);
    QCOMPARE (dial (), quint64 {14074000}); // not what was only asked for
    send (RemoteControl::SetFrequency, number (1, u64 (14080000))); // a repeat
    send (RemoteControl::SetBand, number (2, text ("40m")));        // too soon
    settle (100);
    QCOMPARE (count (RemoteControl::Result), 1);
    QCOMPARE (result ().code, QByteArray {"busy"});
    settle (750);
    QCOMPARE (count (RemoteControl::Result), 2);
    QCOMPARE (result ().number, 1u);
    QCOMPARE (result ().outcome, quint8 {0});
    QCOMPARE (dial (), quint64 {14080000});
    QCOMPARE (window_->calls, (QStringList {"halt", "frequency"}));
  }

  void allowsForRadiosThatRound ()
  {
    start (true);
    window_->step = 100;
    send (RemoteControl::SetFrequency, number (1, u64 (14080055)));
    settle (1000);
    QCOMPARE (result ().outcome, quint8 {0});
    QCOMPARE (dial (), quint64 {14080000});
  }

  void asksAgainIfTheCommandWasLost ()
  {
    start (true);
    window_->drops = 2;
    send (RemoteControl::SetFrequency, number (1, u64 (14080000)));
    settle (4300);
    QCOMPARE (result ().outcome, quint8 {0});
    QCOMPARE (dial (), quint64 {14080000});
    QCOMPARE (window_->calls, (QStringList {"halt", "frequency", "frequency", "frequency"}));
  }

  void findsOutWhereTheRadioIsFirst ()
  {
    start (true, false);
    window_->drops = 99;
    QTimer::singleShot (600, [this] {window_->s.dial_frequency = 14080055; window_->s.confirmed = true;});
    send (RemoteControl::SetFrequency, number (1, u64 (14080000)));
    settle (6800);
    QCOMPARE (result ().code, QByteArray {"no-confirmation"}); // near, but it never moved
  }

  void doesNotAskAgainOnceSomeoneElseActs_data ()
  {
    QTest::addColumn<int> ("who");
    QTest::newRow ("transmit enabled") << 0;
    QTest::newRow ("permission off") << 1;
    QTest::newRow ("tuned by hand") << 2;
  }

  void doesNotAskAgainOnceSomeoneElseActs ()
  {
    QFETCH (int, who);
    start (true);
    window_->drops = 99;
    send (RemoteControl::SetFrequency, number (1, u64 (14080000)));
    settle (900);
    if (0 == who) window_->s.tx_enabled = true;
    if (1 == who) remote_->set_accepting (false);
    if (2 == who) window_->s.dial_frequency = 21074000;
    settle (2500);
    QCOMPARE (window_->calls.count ("frequency"), 1);
  }

  void timesOutIfTheRadioStaysPut ()
  {
    start (true);
    window_->answers = false;
    send (RemoteControl::SetFrequency, number (1, u64 (14074050))); // close, but it never moved
    settle (4800);
    QCOMPARE (count (RemoteControl::Result), 0);
    settle (900);
    QCOMPARE (result ().outcome, quint8 {3});
    QCOMPARE (result ().code, QByteArray {"no-confirmation"});
    QCOMPARE (dial (), quint64 {14074000});
  }

  void haltsBeforeAChangeAndStaysOff ()
  {
    start (true);
    window_->s.tx_enabled = window_->s.transmitting = window_->s.on_air = true;
    window_->stops = false;
    settle ();
    send (RemoteControl::SetBand, number (1, text ("40M")));
    settle (600);
    QVERIFY (window_->calls.size () && window_->calls.count ("halt") == window_->calls.size ()); // waiting
    window_->s.tx_enabled = window_->s.transmitting = false;
    settle (400);
    QVERIFY (!window_->calls.contains ("frequency")); // still keyed
    window_->s.on_air = false;
    settle (1000);
    QCOMPARE (window_->calls.count ("frequency"), 1);
    QCOMPARE (result ().outcome, quint8 {0});
    QCOMPARE (dial (), quint64 {7074000});
    QCOMPARE (stop_reason (), QByteArray {"change"});
    QVERIFY (!window_->s.tx_enabled);
  }

  void changesNothingIfTransmitWontStop ()
  {
    start (true);
    window_->s.on_air = true;
    window_->stops = false;
    send (RemoteControl::SetFrequency, number (1, u64 (14080000)));
    settle (5700);
    QCOMPARE (result ().outcome, quint8 {2});
    QCOMPARE (result ().code, QByteArray {"still-transmitting"});
    QCOMPARE (window_->calls, QStringList {"halt"});
  }

  void setsModeAndSubmode ()
  {
    start (true);
    window_->keeps_submode = false; // the first time
    send (RemoteControl::SetMode, number (1, text ("jt65") + text ("b")));
    settle (900);
    QCOMPARE (window_->calls, (QStringList {"halt", "mode", "submode"}));
    QCOMPARE (result ().outcome, quint8 {0});
    QCOMPARE (window_->s.submode, QString {"B"});
  }

  void saysWhenTheRadioFails ()
  {
    start (true);
    send (RemoteControl::SetFrequency, number (1, u64 (14080000)));
    settle (100);
    remote_->radio_failed ("unplugged");
    settle (100);
    QCOMPARE (result ().outcome, quint8 {2});
    QCOMPARE (result ().code, QByteArray {"radio-error"});
    send (RemoteControl::SetFrequency, number (2, u64 (14080000))); // and isn't stuck
    settle (900);
    QCOMPARE (result ().outcome, quint8 {0});
  }

  void refusesBadValuesAndChangesNothing ()
  {
    start (true);
    window_->s.tx_enabled = true;
    struct {quint32 type; QByteArray body; QByteArray code;} const bad[] = {
      {1101, {}, "bad-message"},
      {1101, u64 (0), "out-of-range"},
      {1101, u64 (99999), "out-of-range"},
      {1101, u64 (~0ull), "out-of-range"},
      {1102, {}, "bad-message"},
      {1102, text ("11m"), "no-frequency"},
      {1102, text (""), "no-frequency"},
      {1102, QByteArray::fromHex ("7fffffff41"), "bad-message"}, // longer than it is
      {1103, text ("FT8"), "bad-message"},
      {1103, text ("CW") + text (""), "bad-value"},
      {1104, {}, "bad-message"},
      {1105, text ("K1ABC FN42"), "bad-value"},
      {1105, {}, "bad-message"},
      {1106, {}, "bad-message"},
      {1106, number (0), "out-of-range"},
      {1106, number (601), "out-of-range"},
      {1107, {}, "bad-message"},
      {1107, "\1", "bad-message"}, // on, without a limit
      {1107, "\1" + number (601), "out-of-range"},
      {1108, {}, "bad-message"},
      {1108, QByteArray (1, 0), "out-of-range"},
      {1108, "\7", "out-of-range"},
      {1109, u32 (1000, 9999), "out-of-range"},
      {1109, QByteArray (4, 0), "bad-message"},
    };
    quint32 n {0};
    for (auto const& b : bad)
      {
        send (b.type, number (++n, b.body));
        for (int i {0}; i < 100 && result ().number != n; ++i) settle (30);
        QCOMPARE (result ().number, n);
        QCOMPARE (result ().outcome, quint8 {1});
        QCOMPARE (result ().code, b.code);
      }
    window_->s.online = false;
    send (RemoteControl::SetFrequency, number (++n, u64 (14080000)));
    for (int i {0}; i < 100 && result ().number != n; ++i) settle (30);
    QCOMPARE (result ().code, QByteArray {"radio-offline"});
    QCOMPARE (window_->calls, QStringList {});
    QVERIFY (window_->s.tx_enabled);
    QCOMPARE (window_->s.rx_offset, 0u);
  }

  void setsSlotAndOffsets ()
  {
    start (true);
    send (RemoteControl::SetSlot, number (1, QByteArray (1, 1)));
    settle (50);
    QCOMPARE (result ().outcome, quint8 {0});
    QVERIFY (window_->s.tx_first);
    send (RemoteControl::SetOffsets, number (2, u32 (700, 800)));
    settle (50);
    send (RemoteControl::SetOffsets, number (3, u32 (RemoteControl::no_change, 900)));
    settle (50);
    QCOMPARE (result ().outcome, quint8 {0});
    QCOMPARE (window_->s.rx_offset, 700u);
    QCOMPARE (window_->s.tx_offset, 900u);
    QCOMPARE (window_->calls, QStringList {}); // transmit isn't touched
  }

  void leavesStockDuplicateCheckAlone ()
  {
    start (true);
    send (RemoteControl::GetCapabilities, number (1)); // the client now uses our schema
    settle ();
    received_.clear ();
    client_->decodes_cleared ();
    send (RemoteControl::GetCapabilities, number (2));
    settle ();
    client_->decodes_cleared (); // the same stock message again
    settle ();
    QCOMPARE (count (NetworkMessage::Clear), 1);
  }
};

QTEST_MAIN (TestRemoteControl)
#include "test_remote_control.moc"
