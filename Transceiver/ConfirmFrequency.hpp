#ifndef CONFIRM_FREQUENCY_HPP__
#define CONFIRM_FREQUENCY_HPP__

#include <functional>
#include <utility>

#include <QScopedPointer>
#include <QTimer>

#include "Transceiver.hpp"

//
// Confirm Frequency (WSJT-W)
//
// For transceivers that aren't polled. Reads the Rx frequency back from
// the rig a little after a new one was asked for, and goes on trying
// until the rig gives one.
//
class ConfirmFrequency final
{
public:
  using Frequency = Transceiver::Frequency;

  // read returns 0 if the rig can't say at the moment
  ConfirmFrequency (std::function<Frequency ()> read, std::function<void (Frequency)> confirmed)
    : read_ {std::move (read)}
    , confirmed_ {std::move (confirmed)}
  {
  }

  // Call on the transceiver's own thread, as with stop ().
  void start ()
  {
    if (!timer_)
      {
        timer_.reset (new QTimer);
        QObject::connect (timer_.data (), &QTimer::timeout, [this] () {check ();});
      }
    timer_->start (first_read);
  }

  void stop () {timer_.reset ();}

private:
  // a read before this could be from before the rig moved
  static int constexpr first_read {1000}; // milliseconds
  static int constexpr read_again {500};

  void check ()
  {
    if (auto const f = read_ ())
      {
        timer_->stop ();
        confirmed_ (f);
      }
    else
      {
        timer_->start (read_again);
      }
  }

  std::function<Frequency ()> read_;
  std::function<void (Frequency)> confirmed_;
  QScopedPointer<QTimer> timer_;
};

#endif
