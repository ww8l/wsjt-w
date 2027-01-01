// A new frequency is confirmed only by a later read from the rig. Uses a
// pretend rig that, like Hamlib, answers from a cache for 500 ms.

#include <QtTest>
#include <QElapsedTimer>

#include "Transceiver/PollingTransceiver.hpp"
#include "Logger.hpp"

namespace
{
  using State = Transceiver::TransceiverState;
}

class PretendRig final
  : public PollingTransceiver
{
public:
  explicit PretendRig (logger_type * logger)
    : PollingTransceiver {logger, 1, nullptr}
  {
  }

  bool moves {true};
  bool readable {true};
  Frequency dial {14074000};

private:
  int do_start () override {update_rx_frequency (dial); return 0;}
  void do_stop () override {}
  void do_frequency (Frequency f, MODE, bool) override
  {
    if (moves) dial = f;
    cache_ = f;
    cached_.start ();
    update_rx_frequency (f);
  }
  void do_tx_frequency (Frequency, MODE, bool) override {}
  void do_mode (MODE) override {}
  void do_ptt (bool) override {}
  void do_poll () override
  {
    if (readable) update_rx_frequency (cached_.isValid () && cached_.elapsed () < 500 ? cache_ : dial);
  }
  bool can_read_frequency () const override {return readable;}

  Frequency cache_ {0};
  QElapsedTimer cached_;
};

class TestConfirmedFrequency
  : public QObject
{
  Q_OBJECT

  QList<State> updates_;

  void run (PretendRig& rig, int ms)
  {
    connect (&rig, &Transceiver::update, this, [this] (State const& s, unsigned) {updates_ << s;});
    rig.start (1);
    QTest::qWait (2000);
    updates_.clear ();
    State s;
    s.online (true);
    s.frequency (14080000);
    rig.set (s, 2);
    QTest::qWait (ms);
  }

private Q_SLOTS:
  void init () {updates_.clear ();}

  void confirmsALaterRead ()
  {
    boost::log::sources::severity_channel_logger_mt<boost::log::trivial::severity_level> log;
    PretendRig rig {&log};
    run (rig, 2200);
    QVERIFY (!updates_.isEmpty ());
    QVERIFY (!updates_.first ().confirmed ()); // only what was asked for
    QCOMPARE (updates_.first ().frequency (), Transceiver::Frequency {14080000});
    QVERIFY (updates_.last ().confirmed ());
    QCOMPARE (updates_.last ().frequency (), Transceiver::Frequency {14080000});
  }

  void neverConfirmsARigThatDidNotMove ()
  {
    boost::log::sources::severity_channel_logger_mt<boost::log::trivial::severity_level> log;
    PretendRig rig {&log};
    rig.moves = false;
    run (rig, 2700);
    for (auto const& s : updates_)
      {
        QVERIFY (!s.confirmed () || Transceiver::Frequency {14074000} == s.frequency ());
      }
    QVERIFY (updates_.last ().confirmed ());
  }

  void neverConfirmsWhatItCannotRead ()
  {
    boost::log::sources::severity_channel_logger_mt<boost::log::trivial::severity_level> log;
    PretendRig rig {&log};
    rig.readable = false;
    run (rig, 2200);
    for (auto const& s : updates_) QVERIFY (!s.confirmed ());
  }
};

QTEST_MAIN (TestConfirmedFrequency)
#include "test_confirmed_frequency.moc"
