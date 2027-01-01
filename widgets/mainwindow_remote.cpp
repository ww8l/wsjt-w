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

extern "C"
{
  void genft8_(char* msg, int* i3, int* n3, char* msgsent, char ft8msgbits[],
               int itone[], fortran_charlen_t, fortran_charlen_t);
  void gen65(char* msg, int* ichk, char msgsent[], int itone[], int* itext);
}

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
    s.tx_enabled = w_->m_auto || w_->ui->autoButton->isChecked ();
    s.transmitting = w_->m_transmitting;
    s.cq_running = s.tx_enabled && 6 == w_->m_ntx && has_messages ();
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

  void disable_tx () override
  {
    if (w_->m_auto || w_->ui->autoButton->isChecked ()) w_->auto_tx_mode (false);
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

  Problem set_cq_message (QString const& text) override
  {
    if (!has_messages ()) return no_messages ();
    auto const problem = check_cq (text);
    if (problem.code.isEmpty ())
      {
        w_->ui->tx6->setText (text);
        w_->on_tx6_editingFinished (); // keeps "CQ POTA" and so on for later
      }
    return problem;
  }

  Problem start_cq () override
  {
    if (!has_messages ()) return no_messages ();
    auto problem = check_cq (w_->ui->tx6->text ().trimmed ());
    if (problem.code.isEmpty ()) problem = check_start ();
    if (problem.code.isEmpty ())
      {
        auto const before = w_->m_ntx;
        select (6);
        problem = turn_on ();
        if (problem.code.size ()) select (before);
      }
    return problem;
  }

  Problem enable_tx () override
  {
    auto problem = check_start ();
    if (problem.code.isEmpty () && has_messages () && message (w_->m_ntx).isEmpty ())
      {
        problem = {"not-available", QString {"Message %1 is empty"}.arg (w_->m_ntx)};
      }
    return problem.code.isEmpty () ? turn_on () : problem;
  }

  Problem select_tx_message (quint8 n) override
  {
    if (!has_messages ()) return no_messages ();
    if (message (n).isEmpty () || (1 == n && !w_->ui->tx1->isEnabled ()))
      {
        return {"not-available", QString {"Message %1 is empty or turned off"}.arg (n)};
      }
    select (n);
    return {};
  }

private:
  // the six messages aren't used in beacon modes or by a Fox
  bool has_messages () const
  {
    static QStringList const without {"WSPR", "FST4W", "Echo", "FreqCal"};
    return !without.contains (w_->m_mode) && MainWindow::SpecOp::FOX != w_->m_specOp;
  }

  Problem no_messages () const
  {
    return {"not-available", "Messages 1 to 6 are not used in this mode"};
  }

  QString message (int n) const
  {
    auto const * ui = w_->ui.data ();
    switch (n)
      {
      case 1: return ui->tx1->text ().trimmed ();
      case 2: return ui->tx2->text ().trimmed ();
      case 3: return ui->tx3->text ().trimmed ();
      case 4: return ui->tx4->text ().trimmed ();
      case 5: return ui->tx5->currentText ().trimmed ();
      default: return ui->tx6->text ().trimmed ();
      }
  }

  // for the next period, a message that is being sent is finished first
  void select (int n)
  {
    bool const restart {w_->m_restart};
    switch (n)
      {
      case 1: w_->on_txb1_clicked (); break;
      case 2: w_->on_txb2_clicked (); break;
      case 3: w_->on_txb3_clicked (); break;
      case 4: w_->on_txb4_clicked (); break;
      case 5: w_->on_txb5_clicked (); break;
      default: w_->on_txb6_clicked (); break;
      }
    w_->m_restart = restart;
  }

  Problem check_start () const
  {
    if ("Echo" == w_->m_mode || "FreqCal" == w_->m_mode)
      {
        return {"not-available", "Transmit can't be started remotely in " + w_->m_mode};
      }
    if (w_->m_tune) return {"not-available", "Tune is on"};
    return {};
  }

  Problem turn_on ()
  {
    w_->tx_watchdog (false);    // as the stock messages do
    w_->auto_tx_mode (true);
    if (w_->m_auto) return {};
    w_->ui->autoButton->setChecked (false);
    return {"not-available", "WSJT-X did not allow transmit to be enabled"};
  }

  // must be a CQ from this station, and fit in the mode's messages
  Problem check_cq (QString const& text)
  {
    auto const& call = w_->m_config.my_callsign ();
    QRegularExpression const form {"^CQ (([A-Z]{1,4}|[0-9]{3}) )?" + QRegularExpression::escape (call.toUpper ())
        + "( [A-R]{2}[0-9]{2})?$"};
    if (call.isEmpty () || !form.match (text).hasMatch ())
      {
        return {"bad-value", "It must be CQ, then up to 4 letters or 3 digits if wanted, then "
            + (call.isEmpty () ? QString {"your callsign, which is not set"} : call) + ", then a 4 character grid if wanted"};
      }
    // the messages that go on the air are made by the same code
    char message[38];
    char sent[38] {};
    w_->ba2msg (text.toLatin1 (), message);
    static int tones[MAX_NUM_SYMBOLS];
    if (w_->is77BitMode ())
      {
        int i3 {0};
        int n3 {0};
        char bits[77];
        genft8_ (message, &i3, &n3, sent, bits, tones, 37, 37);
        sent[37] = 0;
      }
    else
      {
        int check {1};
        int type {0};
        gen65 (message, &check, sent, tones, &type);
        sent[22] = 0;
      }
    if (QString::fromLatin1 (sent).trimmed () != text)
      {
        return {"bad-value", "It does not fit, and would be sent as \"" + QString::fromLatin1 (sent).trimmed () + '"'};
      }
    return {};
  }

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
