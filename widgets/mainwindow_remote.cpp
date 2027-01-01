// The main window's side of WSJT-W's remote control, see RemoteControl.
//
// Changes go through the same functions as the window's own controls.

#include "mainwindow.h"

#include "ui_mainwindow.h"
#include "revision_utils.hpp"
#include "Network/MessageClient.hpp"
#include "Network/RemoteControl.hpp"
#include "models/Bands.hpp"
#include "models/FrequencyList.hpp"

extern qint32 g_iptt;

class RemoteWindow final
  : public RemoteControl::Window
{
  using State = RemoteControl::State;
  using Problem = RemoteControl::Problem;

public:
  explicit RemoteWindow (MainWindow * window)
    : w_ {window}
  {
  }

  bool read (State& s) override
  {
    if (!w_->ui || w_->m_block_udp_status_updates) return false;

    auto const submode = w_->current_submode ();
    s.online = w_->m_config.is_transceiver_online ();
    s.monitoring = w_->m_monitoring;
    s.dial_frequency = w_->m_rigState.frequency ();
    s.mode = w_->m_mode;
    s.submode = submode != QChar::Null ? QString {submode} : QString {};
    s.tx_first = w_->m_txFirst;
    s.tx_enabled = w_->ui->autoButton->isChecked ();
    s.transmitting = w_->m_transmitting;
    s.cq_running = s.tx_enabled && 6 == w_->m_ntx;
    s.tx_message = static_cast<quint8> (w_->m_ntx);
    s.cq_message = w_->ui->tx6->text ();
    s.rx_offset = "FST4W" == w_->m_mode ? w_->ui->sbFST4W_RxFreq->value () : w_->ui->RxFreqSpinBox->value ();
    s.tx_offset = w_->ui->TxFreqSpinBox->value ();
    s.confirmed = s.online && w_->m_rigState.confirmed ();
    s.correction = w_->m_astroCorrection.rx;
    s.on_air = w_->m_transmitting || w_->m_tune || g_iptt || w_->ptt0Timer.isActive () || w_->m_rigState.ptt ();
    return true;
  }

  QString band_of (quint64 f) override
  {
    return w_->m_config.bands ()->find (f);
  }

  void halt () override
  {
    w_->on_stopTxButton_clicked ();
  }

  Problem check_band (QString const& band) override
  {
    if (w_->m_config.frequencies ()->best_working_frequency (band) < 0)
      {
        return {"no-frequency", "WSJT-W has no working frequency for \"" + band + "\" in " + w_->m_mode};
      }
    return {};
  }

  Problem check_mode (QString const& mode, QString const& submode) override
  {
    // Echo and FreqCal take over the frequency, so they are left out
    static QStringList const modes {"FT8", "FT4", "FST4", "FST4W", "JT4", "JT9", "JT65", "Q65", "MSK144", "WSPR"};
    static QHash<QString, QChar> const last_submode {{"JT4", 'G'}, {"JT9", 'H'}, {"JT65", 'C'}, {"Q65", 'F'}};
    if (!modes.contains (mode))
      {
        return {"bad-value", "The mode must be one of " + modes.join (", ")};
      }
    if ("MSK144" == mode && MainWindow::SpecOp::EU_VHF < w_->m_specOp)
      {
        return {"not-available", "MSK144 is not available with the special operating activity that is selected"};
      }
    if (submode.size ())
      {
        if (!last_submode.contains (mode) || ("JT4" != mode && !w_->m_config.enable_VHF_features ()))
          {
            return {"not-available", mode + " has no submodes" + (last_submode.contains (mode)
                                                                 ? " unless VHF and submode features are enabled" : "")};
          }
        if (1 != submode.size () || submode[0] < 'A' || submode[0] > last_submode[mode])
          {
            return {"bad-value", "The submode must be from A to " + QString {last_submode[mode]}};
          }
      }
    return {};
  }

  quint64 set_frequency (quint64 f) override
  {
    w_->m_bandEdited = true;
    w_->band_changed (f);
    return w_->m_freqNominal;
  }

  quint64 set_band (QString const& band) override
  {
    auto const row = w_->m_config.frequencies ()->best_working_frequency (band);
    w_->ui->bandComboBox->setCurrentIndex (row);
    w_->on_bandComboBox_activated (row);
    return w_->m_freqNominal;
  }

  quint64 set_mode (QString const& mode, QString const& submode) override
  {
    if (mode != w_->m_mode) w_->set_mode (mode);
    if (submode.size ()) set_submode (submode);
    return w_->m_freqNominal;
  }

  void set_submode (QString const& submode) override
  {
    w_->ui->sbSubmode->setValue (submode[0].toLatin1 () - 'A');
  }

  Problem set_slot (bool first) override
  {
    auto * box = w_->ui->txFirstCheckBox;
    if (!box->isVisibleTo (w_) || !box->isEnabled ())
      {
        return {"not-available", "The time slot can't be chosen in this mode"};
      }
    box->setChecked (first);
    return {};
  }

  Problem set_offsets (quint32 rx, quint32 tx) override
  {
    bool const beacon {"WSPR" == w_->m_mode || "FST4W" == w_->m_mode};
    auto * rx_box = "FST4W" == w_->m_mode ? w_->ui->sbFST4W_RxFreq : w_->ui->RxFreqSpinBox;
    auto * tx_box = beacon ? w_->ui->WSPRfreqSpinBox : w_->ui->TxFreqSpinBox;
    auto problem = check_offset (rx_box, rx, "receive");
    if (problem.code.isEmpty ()) problem = check_offset (tx_box, tx, "transmit");
    if (problem.code.isEmpty ())
      {
        if (RemoteControl::no_change != rx) rx_box->setValue (rx);
        if (RemoteControl::no_change != tx) tx_box->setValue (tx);
      }
    return problem;
  }

private:
  template<typename Box>
  Problem check_offset (Box const * box, quint32 value, QString const& which)
  {
    if (RemoteControl::no_change == value) return {};
    if (!box->isVisibleTo (w_) || !box->isEnabled ())
      {
        return {"not-available", "The " + which + " offset can't be set just now"};
      }
    if (value < static_cast<quint32> (box->minimum ()) || value > static_cast<quint32> (box->maximum ()))
      {
        return {"out-of-range", QString {"The %1 offset must be from %2 to %3 Hz"}
            .arg (which).arg (box->minimum ()).arg (box->maximum ())};
      }
    return {};
  }

  MainWindow * w_;
};

void MainWindow::setup_remote_control ()
{
  m_remoteControl = new RemoteControl {m_messageClient, PROJECT_BUNDLE_NAME, version ()
                                       , m_config.accept_udp_requests ()
                                       , new RemoteWindow {this}, this};
  connect (&m_config, &Configuration::accept_udp_requests_changed
           , m_remoteControl, &RemoteControl::set_accepting);
  m_remoteControl->watch_operator (ui->stopTxButton);
  m_remoteControl->watch_operator (ui->autoButton);
}
