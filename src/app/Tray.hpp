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
 Engine engine_; QSettings settings_; QSystemTrayIcon tray_; QDialog panel_; QLineEdit* room_; QLabel *status_,*warning_,*audioStatus_; QPushButton *connect_,*generate_,*setup_; QCheckBox *startup_,*bypass_; QTimer refresh_; bool requested_=false; QString notice_; QAudioDevice physical_,cable_,virtualMic_;
 void refresh(); void toggle(); void setupAudio(bool manual); void restore(); void applyAudio(QAudioDevice,QAudioDevice,QAudioDevice); void showPanel(); void persistRoom();
public:
 explicit Tray(bool startInTray = false, QObject* parent = nullptr);
};
}
