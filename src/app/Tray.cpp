#include "app/Tray.hpp"
#include "platform/WindowsSetup.hpp"
#include "platform/windows/NativeEndpoints.hpp"
#include "protocol/RoomCipher.hpp"
#include <QApplication>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QComboBox>
#include <QMenu>
#include <QMediaDevices>
#include <QPainter>
#include <QScreen>
#include <QCursor>
#include <QMessageBox>
#include <QFile>
#include <QFileDialog>
#include <QDialogButtonBox>
#include <QAction>
#include <QStyle>
#include <algorithm>
namespace srv {namespace {
QIcon statusIcon(QColor c){QPixmap p(32,32);p.fill(Qt::transparent);QPainter a(&p);a.setRenderHint(QPainter::Antialiasing);a.setPen(QPen(c,3,Qt::SolidLine,Qt::RoundCap));for(int i=0;i<5;i++){int h=6+(i%3)*6;a.drawLine(5+5*i,16-h/2,5+5*i,16+h/2);}return QIcon(p);}
}
Tray::Tray(bool startInTray, bool diagnostics, QObject* parent):QObject(parent), diagnostics_(diagnostics){panel_.setWindowTitle(diagnostics_ ? "SameRoomVoice - driverless diagnostics" : "SameRoomVoice");panel_.setWindowFlags(Qt::Tool | Qt::WindowTitleHint | Qt::WindowCloseButtonHint);panel_.setMinimumWidth(360);auto* v=new QVBoxLayout(&panel_);auto* title=new QLabel("SameRoomVoice");title->setObjectName("title");v->addWidget(title);auto* sharing=new QLabel("Encrypted local-room microphone sharing. Connected peers receive your raw microphone even if Discord is muted.");sharing->setWordWrap(true);v->addWidget(sharing);v->addWidget(new QLabel("Room code (share only with trusted participants)"));auto* line=new QHBoxLayout;room_=new QLineEdit;room_->setEchoMode(QLineEdit::Password);room_->setPlaceholderText("32 hexadecimal characters");line->addWidget(room_);generate_=new QPushButton("Generate");line->addWidget(generate_);v->addLayout(line);auto* show=new QCheckBox("Show room code");v->addWidget(show);connect_=new QPushButton("Connect");connect_->setObjectName("connectButton");v->addWidget(connect_);status_=new QLabel;warning_=new QLabel;warning_->setObjectName("warningLabel");warning_->setWordWrap(true);audioStatus_=new QLabel;audioStatus_->setWordWrap(true);v->addWidget(status_);v->addWidget(warning_);v->addWidget(audioStatus_);setup_=new QPushButton("Audio configuration");v->addWidget(setup_);startup_=new QCheckBox("Automatically join saved room when launched");v->addWidget(startup_);bypass_=new QCheckBox("Disable cooperative filtering (diagnostic)");v->addWidget(bypass_);
 auto* experimentalAlignment = new QCheckBox("Experimental delay alignment");
 experimentalAlignment->setToolTip("Acoustic alignment for peers without active clock correction. Experimental; prior overlap benchmark regressed.");
 v->addWidget(experimentalAlignment);
 auto* clockCorrection = new QCheckBox("Experimental microphone clock correction");
 clockCorrection->setToolTip("Estimates independent microphone sample rates. Takes priority for a peer once its clocks lock.");
 v->addWidget(clockCorrection);
 QObject::connect(clockCorrection, &QCheckBox::toggled, this, [this](bool enabled) {
     engine_.setClockCorrection(enabled);
     if (!diagnostics_) settings_.setValue("clockCorrection", enabled);
 });
 QObject::connect(experimentalAlignment, &QCheckBox::toggled, this, [this](bool enabled) {
     engine_.setExperimentalAlignment(enabled);
     if (!diagnostics_) settings_.setValue("experimentalAlignment", enabled);
 });
 experimentalAlignment->setChecked(!diagnostics_ && settings_.value("experimentalAlignment", true).toBool());
 clockCorrection->setChecked(!diagnostics_ && settings_.value("clockCorrection", true).toBool());
 if (diagnostics_) {
     auto* explanation = new QLabel("Diagnostics: no virtual microphone, no playback, no Windows default changes. With consent, record raw (left) and filtered (right) audio for up to 60 seconds.");
     explanation->setWordWrap(true);
     v->addWidget(explanation);
     comparison_ = new QPushButton("Record comparison WAV");
     comparison_->setEnabled(false);
     v->addWidget(comparison_);
     QObject::connect(comparison_, &QPushButton::clicked, this, [this] {
         if (recording_) {
             comparisonPending_ = true;
             comparison_->setEnabled(false);
             engine_.stopComparison();
             return;
         }
         const auto path = QFileDialog::getSaveFileName(&panel_, "Save local A/B comparison",
             "SameRoomVoice-comparison.wav", "WAV audio (*.wav)");
         if (path.isEmpty()) return;
         comparisonPending_ = true;
         comparison_->setEnabled(false);
         engine_.startComparison(path);
     });
     QObject::connect(&engine_, &Engine::comparisonState, this,
         [this](bool recording, const QString& detail) {
             recording_ = recording;
             comparisonPending_ = false;
             comparison_->setText(recording ? "Stop and save comparison" : "Record comparison WAV");
             notice_ = detail;
             refresh();
         }, Qt::QueuedConnection);
 }
 auto* hide=new QPushButton("Close to tray");v->addWidget(hide);auto* menu=new QMenu(&panel_);auto* open=menu->addAction("Open SameRoomVoice");auto* conf=menu->addAction("Configure microphone");menu->addSeparator();auto* quit=menu->addAction("Exit");tray_.setContextMenu(menu);tray_.setIcon(statusIcon(Qt::gray));tray_.setToolTip("SameRoomVoice");tray_.show();
 QObject::connect(show,&QCheckBox::toggled,this,[this](bool x){room_->setEchoMode(x?QLineEdit::Normal:QLineEdit::Password);});QObject::connect(generate_,&QPushButton::clicked,this,[this]{try{room_->setText(QString::fromStdString(generateRoomCode()));}catch(const std::exception& e){notice_=QString::fromUtf8(e.what());}});QObject::connect(connect_,&QPushButton::clicked,this,[this]{toggle();});QObject::connect(setup_,&QPushButton::clicked,this,[this]{setupAudio(false);});QObject::connect(conf,&QAction::triggered,this,[this]{setupAudio(true);});QObject::connect(open,&QAction::triggered,this,[this]{showPanel();});QObject::connect(hide,&QPushButton::clicked,&panel_,&QDialog::hide);QObject::connect(quit,&QAction::triggered,qApp,&QApplication::quit);QObject::connect(&tray_,&QSystemTrayIcon::activated,this,[this](QSystemTrayIcon::ActivationReason why){if(why==QSystemTrayIcon::Trigger||why==QSystemTrayIcon::DoubleClick){if(panel_.isVisible())panel_.hide();else showPanel();}});QObject::connect(startup_,&QCheckBox::toggled,this,[this](bool value){settings_.setValue("startup",value);persistRoom();});QObject::connect(bypass_,&QCheckBox::toggled,this,[this](bool value){engine_.setBypass(value);});QObject::connect(&engine_,&Engine::notice,this,[this](const QString& msg){notice_=msg;},Qt::QueuedConnection);QObject::connect(&engine_, &Engine::audioConfigured, this, &Tray::handleAudioConfigured, Qt::QueuedConnection);
 if (!diagnostics_) QObject::connect(qApp, &QCoreApplication::aboutToQuit, this, [] { QString detail; if(!restoreDefaultCapture(detail)) qWarning("%s",qPrintable(detail)); });
 QObject::connect(&refresh_,&QTimer::timeout,this,[this]{refresh();});refresh_.start(1000);restore();refresh();if(!startInTray && (diagnostics_||!requested_||physical_.isNull()||renderEndpoint_.isNull()))showPanel();}
void Tray::positionPanel() {
    auto* screen = panel_.screen();
    if (!screen) screen = QGuiApplication::primaryScreen();
    if (!screen) return;
    const auto area = screen->availableGeometry();
    const auto frame = panel_.frameGeometry();
    constexpr int margin = 10;
    const auto x = std::max(area.left(), area.x() + area.width() - frame.width() - margin);
    const auto y = std::max(area.top(), area.y() + area.height() - frame.height() - margin);
    // QWidget::move accepts the frame's top-left for a top-level window.
    panel_.move(x, y);
}
void Tray::showPanel() {
    panel_.adjustSize();
    auto* screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen) screen = QGuiApplication::primaryScreen();
    // Choose the intended monitor before the native frame is created.
    if (screen) panel_.move(screen->availableGeometry().center() -
                           QPoint(panel_.width()/2, panel_.height()/2));
    panel_.show();
    positionPanel();
    panel_.raise();
    panel_.activateWindow();
    // The native frame margins and layout can settle after show on Windows.
    QTimer::singleShot(0, &panel_, [this] { if (panel_.isVisible()) positionPanel(); });
}
void Tray::persistRoom(){if (diagnostics_) return; auto blob=protectSecret(room_->text());if(!blob.isEmpty())settings_.setValue("secret",blob);else settings_.remove("secret");}
void Tray::toggle(){notice_.clear();if(requested_){requested_=false;engine_.disconnectRoom();}else{try{RoomCipher validation(room_->text().toStdString());}catch(const std::exception& e){notice_=QString::fromUtf8(e.what());refresh();return;}requested_=true;persistRoom();engine_.connectRoom(room_->text());}refresh();}
void Tray::refresh(){const auto oldSize=panel_.size();checkAudioFailure();connect_->setText(requested_?"Disconnect":"Connect");room_->setEnabled(!requested_);generate_->setEnabled(!requested_);bool joined=engine_.joined();int peers=engine_.peers();status_->setText(joined?QString("Connected · Encrypted · %1 peer(s)").arg(peers):requested_?"Connecting / retrying…":"Disconnected");QString warning=notice_;if(joined&&peers==0)warning+="\nNo peers detected. Listening automatically.";if(joined && peers>0) warning += QString("\nPeer clock sync: %1/%2 | best RTT: %3")
    .arg(engine_.synchronizedPeers()).arg(peers)
    .arg(engine_.synchronizedPeers() ? QString("%1 ms").arg(engine_.bestPeerRttUs()/1000.0,0,'f',2) : QString("acquiring"));
if(engine_.invalid())warning+="\nSome packets failed authentication or timing validation. Verify room code and UTC date/time (approximately 24-hour tolerance) if peers are missing.";if(engine_.dropped())warning+=QString("\nDropped audio blocks: %1").arg(engine_.dropped());warning_->setText(warning.trimmed());if (diagnostics_) {
    audioStatus_->setText(engine_.audioReady()
        ? QString("Diagnostic capture and DSP active; no playback.\nMic rate: %1 | corrected peers: %2")
            .arg(engine_.captureClockLocked() ? QString("%1 ppm").arg(engine_.captureRatePpm())
                                              : QString("acquiring / uncertain"))
            .arg(engine_.correctedPeers())
        : QString("Diagnostic audio not configured."));
    comparison_->setEnabled(!comparisonPending_ && (recording_ || engine_.audioReady()));
    setup_->setEnabled(!recording_ && !comparisonPending_);
} else {
    const bool configured = !virtualMic_.isNull() && isDefaultCapture(virtualMic_.id());
    setup_->setEnabled(!pendingAudioRequest_);
    audioStatus_->setText(engine_.audioReady() ? (vbCable_
        ? "VB-CABLE active. Select CABLE Output in your voice app."
        : (configured ? "Internal virtual microphone configured." :
           "Internal audio active; virtual recording endpoint is not verified as default."))
        : (vbCable_ && missingCable_ ? "VB-CABLE is not installed. Click Audio configuration to set up."
                                     : (!notice_.isEmpty() ? QString{} : QString("Audio not configured. Click Audio configuration to set up."))));
}tray_.setIcon(statusIcon(!engine_.audioReady()?QColor("#d25d5d"):!requested_?QColor("#999999"):joined&&peers>0?QColor("#55b886"):QColor("#e3b852")));tray_.setToolTip(status_->text());
    if (panel_.isVisible() && panel_.size() != oldSize)
        QTimer::singleShot(0, &panel_, [this] { if (panel_.isVisible()) positionPanel(); });
}
}
