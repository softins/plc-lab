#pragma once

#include "concealment.h"

#include <QBuffer>
#include <QMainWindow>

#include <memory>

class QAudioSink;
class QButtonGroup;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QSpinBox;

class MainWindow : public QMainWindow
{
public:
    explicit MainWindow ( QWidget* parent = nullptr );
    ~MainWindow() override;

private:
    void load();
    void save();
    void apply();
    void playOrStop();
    void stopPlayback();
    void settingsChanged();
    void updateButtons();
    plc::Settings settings() const;

    plc::Audio m_input;
    plc::Audio m_output;
    QString m_sourcePath;

    QLabel* m_fileLabel = nullptr;
    QLabel* m_outputLabel = nullptr;
    QLabel* m_pendingLabel = nullptr;
    QPushButton* m_loadButton = nullptr;
    QPushButton* m_saveButton = nullptr;
    QPushButton* m_applyButton = nullptr;
    QPushButton* m_playButton = nullptr;
    QButtonGroup* m_packetSize = nullptr;
    QDoubleSpinBox* m_loss = nullptr;
    QComboBox* m_algorithm = nullptr;
    QSpinBox* m_seed = nullptr;

    // QBuffer must outlive QAudioSink; destruction is in reverse member order.
    QBuffer m_playbackBuffer;
    std::unique_ptr<QAudioSink> m_sink;
};
