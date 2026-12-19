#include "mainwindow.h"

#include <QApplication>
#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSink>
#include <QButtonGroup>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMediaDevices>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QRadioButton>
#include <QSaveFile>
#include <QSpinBox>
#include <QStatusBar>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <streambuf>
#include <utility>

namespace
{
class BusyCursor
{
public:
    BusyCursor() { QApplication::setOverrideCursor ( Qt::WaitCursor ); }
    ~BusyCursor() { QApplication::restoreOverrideCursor(); }
};

// Let the portable WAV writer write to a QSaveFile. QSaveFile commits atomically
// and preserves an existing file if writing fails or is interrupted.
class DeviceStreamBuf : public std::streambuf
{
public:
    explicit DeviceStreamBuf ( QIODevice& device ) : m_device ( device ) {}

protected:
    std::streamsize xsputn ( const char* data, std::streamsize count ) override
    {
        std::streamsize done = 0;
        while ( done < count )
        {
            const auto n = m_device.write ( data + done, static_cast<qint64> ( count - done ) );
            if ( n <= 0 ) break;
            done += static_cast<std::streamsize> ( n );
        }
        return done;
    }

    int_type overflow ( int_type ch ) override
    {
        if ( traits_type::eq_int_type ( ch, traits_type::eof() ) )
            return traits_type::not_eof ( ch );
        const auto c = traits_type::to_char_type ( ch );
        return xsputn ( &c, 1 ) == 1 ? ch : traits_type::eof();
    }

private:
    QIODevice& m_device;
};

QString duration ( const plc::Audio& audio )
{
    return QString::number ( double ( audio.frames() ) / plc::SampleRate, 'f', 3 ) + " s";
}

QString channelText ( int channels )
{
    return channels == 1 ? QStringLiteral ( "Mono" ) : QStringLiteral ( "Stereo" );
}
}

MainWindow::MainWindow ( QWidget* parent ) : QMainWindow ( parent )
{
    setWindowTitle ( "PCM Packet Loss Lab" );
    auto* central = new QWidget ( this );
    auto* layout = new QVBoxLayout ( central );
    layout->setContentsMargins ( 18, 18, 18, 12 );
    layout->setSpacing ( 14 );

    auto* fileGroup = new QGroupBox ( "Input audio", central );
    auto* fileLayout = new QVBoxLayout ( fileGroup );
    m_fileLabel = new QLabel ( "No WAV file loaded", fileGroup );
    m_fileLabel->setTextFormat ( Qt::PlainText );
    m_fileLabel->setTextInteractionFlags ( Qt::TextSelectableByMouse );
    m_fileLabel->setWordWrap ( true );
    fileLayout->addWidget ( m_fileLabel );
    layout->addWidget ( fileGroup );

    auto* group = new QGroupBox ( "Packet loss and concealment", central );
    auto* form = new QFormLayout ( group );
    form->setVerticalSpacing ( 10 );

    auto* packetWidget = new QWidget ( group );
    auto* packetLayout = new QVBoxLayout ( packetWidget );
    packetLayout->setContentsMargins ( 0, 0, 0, 0 );
    packetLayout->setSpacing ( 3 );
    m_packetSize = new QButtonGroup ( this );
    const int sizes[] = { 64, 128, 256 };
    for ( int size : sizes )
    {
        auto* radio = new QRadioButton (
            QString ( "%1 samples (%2 ms)" ).arg ( size ).arg ( double ( size ) / 48, 0, 'f', 2 ),
            packetWidget );
        m_packetSize->addButton ( radio, size );
        packetLayout->addWidget ( radio );
        if ( size == 128 ) radio->setChecked ( true );
        connect ( radio, &QRadioButton::clicked, this, &MainWindow::settingsChanged );
    }
    form->addRow ( "Packet size:", packetWidget );

    m_loss = new QDoubleSpinBox ( group );
    m_loss->setDecimals ( 1 );
    m_loss->setRange ( 0.0, 10.0 );
    m_loss->setSingleStep ( 0.1 );
    m_loss->setSuffix ( " %" );
    m_loss->setValue ( 1.0 );
    m_loss->setKeyboardTracking ( false );
    form->addRow ( "Packet loss:", m_loss );

    m_algorithm = new QComboBox ( group );
    m_algorithm->addItem ( "Zero samples", static_cast<int> ( plc::Algorithm::Zero ) );
    m_algorithm->addItem ( "Linear interpolation", static_cast<int> ( plc::Algorithm::Linear ) );
    form->addRow ( "Algorithm:", m_algorithm );

    m_seed = new QSpinBox ( group );
    m_seed->setRange ( 0, std::numeric_limits<int>::max() );
    m_seed->setValue ( 1 );
    m_seed->setKeyboardTracking ( false );
    m_seed->setToolTip ( "Keep the same seed, packet size and loss percentage to compare algorithms on identical losses." );
    form->addRow ( "Random seed:", m_seed );
    layout->addWidget ( group );

    auto* outputGroup = new QGroupBox ( "Output audio", central );
    auto* outputLayout = new QVBoxLayout ( outputGroup );
    m_outputLabel = new QLabel ( "No output yet", outputGroup );
    m_outputLabel->setWordWrap ( true );
    m_outputLabel->setTextFormat ( Qt::PlainText );
    m_pendingLabel = new QLabel ( outputGroup );
    m_pendingLabel->setWordWrap ( true );
    m_pendingLabel->hide();
    outputLayout->addWidget ( m_outputLabel );
    outputLayout->addWidget ( m_pendingLabel );
    layout->addWidget ( outputGroup );

    auto* buttons = new QHBoxLayout;
    m_loadButton = new QPushButton ( "&Load...", central );
    m_saveButton = new QPushButton ( "&Save...", central );
    m_applyButton = new QPushButton ( "&Apply", central );
    m_playButton = new QPushButton ( "&Play", central );
    for ( auto* button : { m_loadButton, m_saveButton, m_applyButton, m_playButton } )
        buttons->addWidget ( button );
    layout->addLayout ( buttons );
    layout->addStretch();
    setCentralWidget ( central );

    connect ( m_loadButton, &QPushButton::clicked, this, &MainWindow::load );
    connect ( m_saveButton, &QPushButton::clicked, this, &MainWindow::save );
    connect ( m_applyButton, &QPushButton::clicked, this, &MainWindow::apply );
    connect ( m_playButton, &QPushButton::clicked, this, &MainWindow::playOrStop );
    connect ( m_loss, qOverload<double> ( &QDoubleSpinBox::valueChanged ), this, &MainWindow::settingsChanged );
    connect ( m_seed, qOverload<int> ( &QSpinBox::valueChanged ), this, &MainWindow::settingsChanged );
    connect ( m_algorithm, qOverload<int> ( &QComboBox::currentIndexChanged ), this, &MainWindow::settingsChanged );
    updateButtons();
    statusBar()->showMessage ( "Load a mono or stereo WAV file to begin." );
    resize ( 540, 430 );
}

MainWindow::~MainWindow()
{
    stopPlayback();
}

void MainWindow::updateButtons()
{
    m_applyButton->setEnabled ( m_input.valid() );
    m_saveButton->setEnabled ( m_output.valid() );
    m_playButton->setEnabled ( m_output.valid() );
}

void MainWindow::settingsChanged()
{
    if ( m_input.valid() )
    {
        m_pendingLabel->setText ( "Settings changed. Apply to update the output before playing or saving it." );
        m_pendingLabel->show();
    }
}

plc::Settings MainWindow::settings() const
{
    plc::Settings s;
    s.packetFrames = m_packetSize->checkedId();
    s.lossTenths = static_cast<int> ( std::lround ( m_loss->value() * 10.0 ) );
    s.seed = static_cast<std::uint32_t> ( m_seed->value() );
    s.algorithm = static_cast<plc::Algorithm> ( m_algorithm->currentData().toInt() );
    return s;
}

void MainWindow::load()
{
    const auto path = QFileDialog::getOpenFileName (
        this, "Load WAV file", m_sourcePath, "WAV files (*.wav *.wave);;All files (*)" );
    if ( path.isEmpty() ) return;

    stopPlayback();
    try
    {
        plc::WavInfo info;
        plc::Audio input, output;
        {
            BusyCursor busy;
            // std::filesystem::path preserves Unicode Windows filenames.
            std::ifstream file ( std::filesystem::path ( path.toStdU16String() ), std::ios::binary );
            if ( !file ) throw std::runtime_error ( "Could not open the input WAV file." );
            input = plc::readWav ( file, &info );
            output = input; // Play the clean reference immediately after loading.
        }
        m_input = std::move ( input );
        m_output = std::move ( output );
        m_sourcePath = path;

        setWindowTitle ( QString ( "%1 - PCM Packet Loss Lab" ).arg ( QFileInfo ( path ).fileName() ) );
        m_fileLabel->setText ( QString ( "%1\n%2 | %3 | %4 Hz, %5-bit %6%7" )
            .arg ( QFileInfo ( path ).fileName() )
            .arg ( channelText ( m_input.channels ) ).arg ( duration ( m_input ) )
            .arg ( info.sampleRate ).arg ( info.bitsPerSample )
            .arg ( info.floatingPoint ? "float" : "PCM" )
            .arg ( info.sampleRate == plc::SampleRate ? "" : " (resampled to 48000 Hz)" ) );
        m_fileLabel->setToolTip ( path );
        m_outputLabel->setText ( "Clean reference (48 kHz). No packet loss applied." );
        m_pendingLabel->setText ( "Select settings and press Apply to simulate packet loss." );
        m_pendingLabel->show();
        updateButtons();
        statusBar()->showMessage ( "Loaded successfully." );
    }
    catch ( const std::exception& e )
    {
        QMessageBox::warning ( this, "Load failed", QString::fromUtf8 ( e.what() ) );
    }
}

void MainWindow::save()
{
    QFileDialog dialog ( this, "Save output WAV", QFileInfo ( m_sourcePath ).absolutePath(),
                         "WAV files (*.wav)" );
    dialog.setAcceptMode ( QFileDialog::AcceptSave );
    dialog.setFileMode ( QFileDialog::AnyFile );
    dialog.setDefaultSuffix ( "wav" );
    dialog.setOption ( QFileDialog::DontConfirmOverwrite, false );
    dialog.selectFile ( QFileInfo ( m_sourcePath ).completeBaseName() + "-plc.wav" );
    if ( dialog.exec() != QDialog::Accepted ) return;
    const auto path = dialog.selectedFiles().constFirst();
    try
    {
        BusyCursor busy;
        QSaveFile file ( path );
        if ( !file.open ( QIODevice::WriteOnly ) )
            throw std::runtime_error ( file.errorString().toStdString() );
        DeviceStreamBuf buffer ( file );
        std::ostream stream ( &buffer );
        plc::writeWav ( stream, m_output );
        if ( !file.commit() )
            throw std::runtime_error ( file.errorString().toStdString() );
        statusBar()->showMessage ( QString ( "Saved %1" ).arg ( QFileInfo ( path ).fileName() ) );
    }
    catch ( const std::exception& e )
    {
        QMessageBox::warning ( this, "Save failed", QString::fromUtf8 ( e.what() ) );
    }
}

void MainWindow::apply()
{
    stopPlayback();
    try
    {
        const auto s = settings();
        plc::Statistics stats;
        {
            BusyCursor busy;
            m_output = plc::apply ( m_input, s, &stats );
        }
        const double actual = stats.packets ? 100.0 * stats.lostPackets / stats.packets : 0.0;
        m_outputLabel->setText (
            QString ( "%1 | %2 samples/packet | Seed %3\n"
                      "%4 of %5 packets lost (%6% actual, %7% requested)\n"
                      "%8 audio frames concealed" )
                .arg ( m_algorithm->currentText() ).arg ( s.packetFrames ).arg ( s.seed )
                .arg ( static_cast<qulonglong> ( stats.lostPackets ) )
                .arg ( static_cast<qulonglong> ( stats.packets ) )
                .arg ( actual, 0, 'f', 2 ).arg ( s.lossTenths / 10.0, 0, 'f', 1 )
                .arg ( static_cast<qulonglong> ( stats.lostFrames ) ) );
        m_pendingLabel->hide();
        statusBar()->showMessage ( "Output updated. Ready to play or save." );
        updateButtons();
    }
    catch ( const std::exception& e )
    {
        QMessageBox::warning ( this, "Apply failed", QString::fromUtf8 ( e.what() ) );
    }
}

void MainWindow::playOrStop()
{
    if ( m_sink )
    {
        stopPlayback();
        statusBar()->showMessage ( "Playback stopped." );
        return;
    }

    try
    {
        const auto device = QMediaDevices::defaultAudioOutput();
        if ( device.isNull() ) throw std::runtime_error ( "No default audio output device was found." );

        QAudioFormat format;
        format.setSampleRate ( plc::SampleRate );
        format.setChannelCount ( m_output.channels );
        format.setSampleFormat ( QAudioFormat::Int16 );
        // Many Windows devices expose stereo but not mono. Duplicate mono
        // samples for playback only; the actual output buffer/file stays mono.
        if ( !device.isFormatSupported ( format ) && m_output.channels == 1 )
            format.setChannelCount ( 2 );
        if ( !device.isFormatSupported ( format ) )
            throw std::runtime_error ( "The default device does not support 48 kHz signed 16-bit audio in this channel configuration." );

        const int channels = format.channelCount();
        if ( m_output.frames() > static_cast<std::size_t> ( std::numeric_limits<qsizetype>::max() ) / ( channels * 2 ) )
            throw std::runtime_error ( "Output is too large to play from memory." );

        QByteArray bytes;
        {
            BusyCursor busy;
            bytes.resize ( static_cast<qsizetype> ( m_output.frames() * channels * 2 ) );
            char* p = bytes.data();
            for ( std::size_t frame = 0; frame < m_output.frames(); ++frame )
            {
                for ( int ch = 0; ch < channels; ++ch )
                {
                    const auto value = plc::toPcm16 ( m_output.samples[frame * m_output.channels + ( m_output.channels == 1 ? 0 : ch )] );
                    // QAudioFormat::Int16 is in host byte order.
                    std::memcpy ( p, &value, sizeof ( value ) );
                    p += sizeof ( value );
                }
            }
        }
        m_playbackBuffer.setData ( bytes );
        if ( !m_playbackBuffer.open ( QIODevice::ReadOnly ) )
            throw std::runtime_error ( "Could not open the playback buffer." );
        m_sink = std::make_unique<QAudioSink> ( device, format );
        // A queued callback avoids destroying a sink while it is emitting a
        // signal. The guarded pointer also ignores events from an old sink.
        QPointer<QAudioSink> sink ( m_sink.get() );
        connect ( m_sink.get(), &QAudioSink::stateChanged, this, [this, sink]()
        {
            if ( !sink || sink.data() != m_sink.get() ) return;
            const auto state = sink->state();
            const auto error = sink->error();
            if ( state == decltype ( state )::IdleState && m_playbackBuffer.atEnd() )
            {
                stopPlayback();
                statusBar()->showMessage ( "Playback finished." );
            }
            else if ( state == decltype ( state )::StoppedState )
            {
                stopPlayback();
                if ( error != decltype ( error )::NoError )
                    QMessageBox::warning ( this, "Playback failed", "Audio output stopped with an error." );
                statusBar()->showMessage ( "Playback stopped." );
            }
        }, Qt::QueuedConnection );
        m_playButton->setText ( "&Stop" );
        statusBar()->showMessage ( QString ( "Playing through %1" ).arg ( device.description() ) );
        m_sink->start ( &m_playbackBuffer );
        const auto state = m_sink->state();
        const auto error = m_sink->error();
        if ( state == decltype ( state )::StoppedState && error != decltype ( error )::NoError )
            throw std::runtime_error ( "Could not start the default audio output device." );
    }
    catch ( const std::exception& e )
    {
        stopPlayback();
        QMessageBox::warning ( this, "Playback failed", QString::fromUtf8 ( e.what() ) );
    }
}

void MainWindow::stopPlayback()
{
    if ( m_sink )
    {
        disconnect ( m_sink.get(), nullptr, this, nullptr );
        m_sink->stop();
        m_sink.reset();
    }
    m_playbackBuffer.close();
    m_playbackBuffer.setData ( QByteArray() );
    m_playButton->setText ( "&Play" );
}
