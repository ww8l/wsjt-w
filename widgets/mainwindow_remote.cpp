// The main window's side of WSJT-W's remote control, see RemoteControl.

#include "mainwindow.h"

#include "ui_mainwindow.h"
#include "revision_utils.hpp"
#include "Network/MessageClient.hpp"
#include "Network/RemoteControl.hpp"
#include "models/Bands.hpp"

void MainWindow::setup_remote_control ()
{
  m_remoteControl = new RemoteControl {m_messageClient, PROJECT_BUNDLE_NAME, version ()
                                       , m_config.accept_udp_requests ()
                                       , [this] (RemoteControl::State& s) {return remote_state (s);}
                                       , this};
  connect (&m_config, &Configuration::accept_udp_requests_changed
           , m_remoteControl, &RemoteControl::set_accepting);
  m_remoteControl->watch_operator (ui->stopTxButton);
  m_remoteControl->watch_operator (ui->autoButton);
}

bool MainWindow::remote_state (RemoteControl::State& s) const
{
  if (!ui || m_block_udp_status_updates) return false;

  auto const submode = current_submode ();
  s.online = m_config.is_transceiver_online ();
  s.monitoring = m_monitoring;
  s.dial_frequency = m_rigState.frequency ();
  s.band = s.dial_frequency ? m_config.bands ()->find (s.dial_frequency) : QString {};
  s.mode = m_mode;
  s.submode = submode != QChar::Null ? QString {submode} : QString {};
  s.tx_first = m_txFirst;
  s.tx_enabled = ui->autoButton->isChecked ();
  s.transmitting = m_transmitting;
  s.cq_running = s.tx_enabled && 6 == m_ntx;
  s.tx_message = static_cast<quint8> (m_ntx);
  s.cq_message = ui->tx6->text ();
  s.rx_offset = "FST4W" == m_mode ? ui->sbFST4W_RxFreq->value () : ui->RxFreqSpinBox->value ();
  s.tx_offset = ui->TxFreqSpinBox->value ();
  return true;
}
