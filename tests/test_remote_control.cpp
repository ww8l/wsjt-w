// The added UDP messages, over a real loopback socket. No radio, no window.

#include <QtTest>
#include <QDataStream>
#include <QHostAddress>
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
}

class TestRemoteControl
  : public QObject
{
  Q_OBJECT

  QScopedPointer<QUdpSocket> server_;
  QScopedPointer<MessageClient> client_;
  QScopedPointer<RemoteControl> remote_;
  RemoteControl::State state_;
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

  void start (bool accepting)
  {
    state_ = RemoteControl::State {};
    state_.mode = "FT8";
    state_.tx_message = 6;
    received_.clear ();
    server_.reset (new QUdpSocket);
    QVERIFY (server_->bind (QHostAddress::LocalHost));
    client_.reset (new MessageClient {id, "0.1.0", "test", "127.0.0.1", server_->localPort (), {}, 1});
    client_->enable (accepting);
    remote_.reset (new RemoteControl {client_.data (), "WSJT-W", "0.1.0", accepting
                                      , [this] (RemoteControl::State& s) {s = state_; return true;}});
    settle ();
    QVERIFY (client_port_);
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
    quint32 protocol, limit, timeout, commands, command;
    QByteArray name, version;
    bool accepting;
    in >> protocol >> name >> version >> accepting >> limit >> timeout >> commands >> command;
    QCOMPARE (protocol, 1u);
    QCOMPARE (name, QByteArray {"WSJT-W"});
    QCOMPARE (version, QByteArray {"0.1.0"});
    QVERIFY (accepting);
    QCOMPARE (limit, 600u);
    QCOMPARE (timeout, 30u);
    QCOMPARE (commands, 1u);
    QCOMPARE (command, 1100u);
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
    for (quint32 type = 1101; type <= 1111; ++type)
      {
        send (type, number (type));
        settle (30);
        QCOMPARE (result ().number, type);
        QCOMPARE (result ().type, type);
        QCOMPARE (result ().outcome, quint8 {1});
        QCOMPARE (result ().code, QByteArray {"not-supported"});
      }
    QCOMPARE (count (RemoteControl::Result), 11);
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
    state_.tx_first = true;
    settle (500);
    QCOMPARE (count (RemoteControl::ControlState), 1);
  }

  void saysWhyTransmitStopped ()
  {
    start (true);
    QCOMPARE (stop_reason (), QByteArray {});
    remote_->note_stop ("watchdog"); // transmit is off, so not a stop

    state_.tx_enabled = true;
    settle ();
    state_.tx_enabled = false;
    settle ();
    QCOMPARE (stop_reason (), QByteArray {"program"});

    state_.tx_enabled = state_.transmitting = true; // since the last poll
    remote_->note_stop ("halt-command");
    remote_->note_stop ("operator");                // the first one counts
    state_.tx_enabled = false;
    settle ();
    QCOMPARE (stop_reason (), QByteArray {"program"}); // still on the air
    state_.transmitting = false;
    settle ();
    QCOMPARE (stop_reason (), QByteArray {"halt-command"});
  }

  void noticesTheOperator ()
  {
    start (true);
    QWidget button;
    button.resize (50, 20);
    remote_->watch_operator (&button);
    state_.tx_enabled = true;
    settle ();
    QTest::mouseClick (&button, Qt::LeftButton);
    state_.tx_enabled = false;
    settle ();
    QCOMPARE (stop_reason (), QByteArray {"operator"});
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
