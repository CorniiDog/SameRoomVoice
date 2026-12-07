#pragma once
#include <QObject>
#include <QSystemTrayIcon>
#include <QSettings>
#include <QAudioDevice>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QCheckBox>
#include <QTimer>
#include "app/Engine.hpp"
namespace srv {
class Tray final:public QObject {
 Q_OBJECT
 Engine engine_; QSettings settings_; QSystemTrayIcon tray_; QDialog panel_; QLineEdit* room_; QLabel *status_,*warning_,*audioStatus_; QPushButton *connect_,*generate_,*setup_; QCheckBox *startup_,*bypass_; QTimer refresh_; bool requested_=false;
 QPushButton* comparison_ = nullptr;
 bool diagnostics_ = false, recording_ = false, comparisonPending_ = false;
 bool audioSetupOpen_ = false, missingCable_ = false, microphonePermissionPopupShown_ = false;
 quint64 pendingAudioRequest_=0;
 bool changeDefaults_=false, autoJoin_=false, previouslyReady_=false, vbCable_=true; QString notice_; QAudioDevice physical_,renderEndpoint_,virtualMic_;
 void refresh(); void toggle(); void setupAudio(bool manual); void restore(); void applyAudio(const QAudioDevice& input, bool vbCable = false); void showPanel(); void positionPanel(); void persistRoom();
 void handleAudioConfigured(quint64 request, bool success);
 void checkAudioFailure();
 void showMicrophonePermissionWarning();
public:
 explicit Tray(bool startInTray = false, bool diagnostics = false, QObject* parent = nullptr);
};
}
