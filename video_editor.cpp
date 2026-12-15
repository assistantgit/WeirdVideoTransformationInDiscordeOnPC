#include "video_transform.h"

#include <QAudioOutput>
#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGraphicsPixmapItem>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QLabel>
#include <QMediaPlayer>
#include <QMessageBox>
#include <QProgressBar>
#include <QProcess>
#include <QPushButton>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVideoFrame>
#include <QVideoSink>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

struct EditorKeyframe {
    qint64 timeMs;
    video_transform::Size size;
};

class PreviewView final : public QGraphicsView {
public:
    explicit PreviewView(QGraphicsScene* scene, QWidget* parent = nullptr)
        : QGraphicsView(scene, parent) {
        setAlignment(Qt::AlignCenter);
        setBackgroundBrush(QColor("#16181d"));
        setFrameShape(QFrame::NoFrame);
        setRenderHint(QPainter::SmoothPixmapTransform);
        setMinimumHeight(240);
    }

protected:
    void resizeEvent(QResizeEvent* event) override {
        QGraphicsView::resizeEvent(event);
        if (!sceneRect().isEmpty()) {
            fitInView(sceneRect(), Qt::KeepAspectRatio);
        }
    }
};

class VideoEditor final : public QWidget {
public:
    explicit VideoEditor(QWidget* parent = nullptr)
        : QWidget(parent),
          player_(new QMediaPlayer(this)),
          audioOutput_(new QAudioOutput(this)),
          videoSink_(new QVideoSink(this)),
          scene_(new QGraphicsScene(this)),
          frameItem_(scene_->addPixmap(QPixmap())),
          exporter_(new QProcess(this)) {
        setWindowTitle(QStringLiteral("WeirdM — редактор відео з ключовими точками"));
        resize(1040, 900);
        setMinimumSize(780, 760);

        buildInterface();
        connectSignals();

        scene_->setBackgroundBrush(QColor("#16181d"));
        scene_->setSceneRect(0, 0, 1280, 720);
        player_->setVideoOutput(videoSink_);
        player_->setAudioOutput(audioOutput_);
        audioOutput_->setVolume(0.8);
        exporter_->setProcessChannelMode(QProcess::SeparateChannels);
#ifdef _WIN32
        exporter_->setCreateProcessArgumentsModifier(
            [](QProcess::CreateProcessArguments* arguments) {
                arguments->flags |= CREATE_NO_WINDOW;
            }
        );
#endif
    }

protected:
    void closeEvent(QCloseEvent* event) override {
        if (isExporting_) {
            QMessageBox::information(
                this,
                QStringLiteral("Експорт триває"),
                QStringLiteral("Дочекайтеся завершення експорту, перш ніж закривати редактор.")
            );
            event->ignore();
            return;
        }
        QWidget::closeEvent(event);
    }

private:
    QMediaPlayer* player_;
    QAudioOutput* audioOutput_;
    QVideoSink* videoSink_;
    QGraphicsScene* scene_;
    QGraphicsPixmapItem* frameItem_;
    QProcess* exporter_;

    PreviewView* preview_ = nullptr;
    QPushButton* openButton_ = nullptr;
    QPushButton* saveButton_ = nullptr;
    QPushButton* playButton_ = nullptr;
    QPushButton* addKeyframeButton_ = nullptr;
    QPushButton* updateKeyframeButton_ = nullptr;
    QPushButton* deleteKeyframeButton_ = nullptr;
    QPushButton* exportButton_ = nullptr;
    QSlider* positionSlider_ = nullptr;
    QComboBox* interpolationCombo_ = nullptr;
    QSpinBox* widthSpin_ = nullptr;
    QSpinBox* heightSpin_ = nullptr;
    QComboBox* horizontalAnchorCombo_ = nullptr;
    QComboBox* verticalAnchorCombo_ = nullptr;
    QTableWidget* keyframeTable_ = nullptr;
    QLabel* inputLabel_ = nullptr;
    QLabel* outputLabel_ = nullptr;
    QLabel* geometryLabel_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    QProgressBar* progressBar_ = nullptr;

    QString inputPath_;
    QString outputPath_;
    QString progressBuffer_;
    QString errorOutput_;
    QSize sourceSize_;
    QImage latestFrame_;
    std::vector<EditorKeyframe> keyframes_;
    int selectedKeyframeIndex_ = -1;
    bool keyframesInitialized_ = false;
    bool pauseOnFirstFrame_ = false;
    bool isExporting_ = false;

    void buildInterface() {
        auto* root = new QVBoxLayout(this);
        root->setContentsMargins(18, 18, 18, 18);
        root->setSpacing(9);

        auto* title = new QLabel(QStringLiteral("WeirdM Video Editor"));
        QFont titleFont = title->font();
        titleFont.setPointSize(titleFont.pointSize() + 5);
        titleFont.setBold(true);
        title->setFont(titleFont);
        root->addWidget(title);

        auto* fileRow = new QHBoxLayout();
        openButton_ = new QPushButton(QStringLiteral("Відкрити відео…"));
        inputLabel_ = new QLabel(QStringLiteral("Відео не вибрано"));
        inputLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        fileRow->addWidget(openButton_);
        fileRow->addWidget(inputLabel_, 1);
        root->addLayout(fileRow);

        preview_ = new PreviewView(scene_, this);
        root->addWidget(preview_, 1);
        geometryLabel_ = new QLabel(QStringLiteral("Розмір кадру: —"));
        geometryLabel_->setAlignment(Qt::AlignCenter);
        root->addWidget(geometryLabel_);

        auto* transportRow = new QHBoxLayout();
        playButton_ = new QPushButton(QStringLiteral("Відтворити"));
        playButton_->setEnabled(false);
        positionSlider_ = new QSlider(Qt::Horizontal);
        positionSlider_->setRange(0, 0);
        transportRow->addWidget(playButton_);
        transportRow->addWidget(positionSlider_, 1);
        root->addLayout(transportRow);

        auto* options = new QGroupBox(QStringLiteral("Ключові точки зміни розміру"));
        auto* optionsGrid = new QGridLayout(options);

        interpolationCombo_ = new QComboBox();
        interpolationCombo_->addItem(QStringLiteral("Лінійна"), QStringLiteral("linear"));
        interpolationCombo_->addItem(QStringLiteral("Плавна (Ease in/out)"), QStringLiteral("smooth"));

        widthSpin_ = new QSpinBox();
        widthSpin_->setRange(2, 16384);
        widthSpin_->setSingleStep(2);
        heightSpin_ = new QSpinBox();
        heightSpin_->setRange(2, 16384);
        heightSpin_->setSingleStep(2);

        horizontalAnchorCombo_ = new QComboBox();
        horizontalAnchorCombo_->addItem(QStringLiteral("Залишити лівий край"), QStringLiteral("left"));
        horizontalAnchorCombo_->addItem(QStringLiteral("Залишити центр"), QStringLiteral("center"));
        horizontalAnchorCombo_->addItem(QStringLiteral("Залишити правий край"), QStringLiteral("right"));
        horizontalAnchorCombo_->setCurrentIndex(1);

        verticalAnchorCombo_ = new QComboBox();
        verticalAnchorCombo_->addItem(QStringLiteral("Залишити верхній край"), QStringLiteral("top"));
        verticalAnchorCombo_->addItem(QStringLiteral("Залишити центр"), QStringLiteral("center"));
        verticalAnchorCombo_->addItem(QStringLiteral("Залишити нижній край"), QStringLiteral("bottom"));
        verticalAnchorCombo_->setCurrentIndex(1);

        keyframeTable_ = new QTableWidget(0, 3);
        keyframeTable_->setHorizontalHeaderLabels({
            QStringLiteral("Час"),
            QStringLiteral("Ширина"),
            QStringLiteral("Висота")
        });
        keyframeTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
        keyframeTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        keyframeTable_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
        keyframeTable_->verticalHeader()->setVisible(false);
        keyframeTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
        keyframeTable_->setSelectionMode(QAbstractItemView::SingleSelection);
        keyframeTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        keyframeTable_->setMinimumHeight(100);
        keyframeTable_->setMaximumHeight(135);

        addKeyframeButton_ = new QPushButton(QStringLiteral("Додати точку тут"));
        updateKeyframeButton_ = new QPushButton(QStringLiteral("Оновити вибрану"));
        deleteKeyframeButton_ = new QPushButton(QStringLiteral("Видалити точку"));
        addKeyframeButton_->setEnabled(false);
        updateKeyframeButton_->setEnabled(false);
        deleteKeyframeButton_->setEnabled(false);

        optionsGrid->addWidget(new QLabel(QStringLiteral("Інтерполяція між точками:")), 0, 0);
        optionsGrid->addWidget(interpolationCombo_, 0, 1, 1, 3);
        optionsGrid->addWidget(new QLabel(QStringLiteral("Ширина в точці (px):")), 1, 0);
        optionsGrid->addWidget(widthSpin_, 1, 1);
        optionsGrid->addWidget(new QLabel(QStringLiteral("Висота в точці (px):")), 1, 2);
        optionsGrid->addWidget(heightSpin_, 1, 3);
        optionsGrid->addWidget(new QLabel(QStringLiteral("Обрізання по горизонталі:")), 2, 0);
        optionsGrid->addWidget(horizontalAnchorCombo_, 2, 1);
        optionsGrid->addWidget(new QLabel(QStringLiteral("Обрізання по вертикалі:")), 2, 2);
        optionsGrid->addWidget(verticalAnchorCombo_, 2, 3);
        optionsGrid->addWidget(keyframeTable_, 3, 0, 1, 4);

        auto* keyframeButtons = new QHBoxLayout();
        keyframeButtons->addWidget(addKeyframeButton_);
        keyframeButtons->addWidget(updateKeyframeButton_);
        keyframeButtons->addWidget(deleteKeyframeButton_);
        optionsGrid->addLayout(keyframeButtons, 4, 0, 1, 4);
        root->addWidget(options);

        auto* outputRow = new QHBoxLayout();
        saveButton_ = new QPushButton(QStringLiteral("Зберегти як…"));
        outputLabel_ = new QLabel(QStringLiteral("Місце збереження не вибрано"));
        outputLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
        outputRow->addWidget(saveButton_);
        outputRow->addWidget(outputLabel_, 1);
        root->addLayout(outputRow);

        auto* actionRow = new QHBoxLayout();
        statusLabel_ = new QLabel(QStringLiteral("Додавайте точки на таймлайні, щоб змінювати розмір у різні моменти."));
        statusLabel_->setWordWrap(true);
        progressBar_ = new QProgressBar();
        progressBar_->setRange(0, 100);
        progressBar_->setValue(0);
        progressBar_->setVisible(false);
        exportButton_ = new QPushButton(QStringLiteral("Створити WebM"));
        exportButton_->setEnabled(false);
        actionRow->addWidget(statusLabel_, 1);
        actionRow->addWidget(progressBar_);
        actionRow->addWidget(exportButton_);
        root->addLayout(actionRow);

        setStyleSheet(
            "QWidget { background: #202329; color: #eceff4; }"
            "QGroupBox { border: 1px solid #454a54; border-radius: 6px; margin-top: 8px; padding-top: 8px; }"
            "QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 4px; }"
            "QPushButton { background: #3b82f6; border: 0; border-radius: 5px; "
            "padding: 7px 10px; color: white; }"
            "QPushButton:disabled { background: #454a54; color: #a0a5ae; }"
            "QComboBox, QSpinBox, QTableWidget { background: #2b2f36; border: 1px solid #454a54; "
            "border-radius: 4px; padding: 4px; }"
            "QSlider::groove:horizontal { height: 5px; background: #454a54; border-radius: 2px; }"
            "QSlider::handle:horizontal { background: #60a5fa; width: 14px; margin: -5px 0; border-radius: 7px; }"
            "QProgressBar { border: 1px solid #454a54; border-radius: 4px; min-width: 100px; text-align: center; }"
            "QProgressBar::chunk { background: #3b82f6; border-radius: 3px; }"
        );
    }

    void connectSignals() {
        connect(openButton_, &QPushButton::clicked, this, [this] {
            chooseInput();
        });
        connect(saveButton_, &QPushButton::clicked, this, [this] {
            chooseOutput();
        });
        connect(playButton_, &QPushButton::clicked, this, [this] {
            if (player_->playbackState() == QMediaPlayer::PlayingState) {
                player_->pause();
            } else {
                if (player_->duration() > 0 && player_->position() >= player_->duration()) {
                    player_->setPosition(0);
                }
                player_->play();
            }
        });
        connect(addKeyframeButton_, &QPushButton::clicked, this, [this] {
            addKeyframe();
        });
        connect(updateKeyframeButton_, &QPushButton::clicked, this, [this] {
            updateSelectedKeyframe();
        });
        connect(deleteKeyframeButton_, &QPushButton::clicked, this, [this] {
            deleteSelectedKeyframe();
        });
        connect(exportButton_, &QPushButton::clicked, this, [this] {
            startExport();
        });
        connect(interpolationCombo_, &QComboBox::currentIndexChanged, this, [this] {
            refreshPreview();
        });
        connect(widthSpin_, &QSpinBox::valueChanged, this, [this] {
            refreshPreview();
        });
        connect(heightSpin_, &QSpinBox::valueChanged, this, [this] {
            refreshPreview();
        });
        connect(horizontalAnchorCombo_, &QComboBox::currentIndexChanged, this, [this] {
            refreshPreview();
        });
        connect(verticalAnchorCombo_, &QComboBox::currentIndexChanged, this, [this] {
            refreshPreview();
        });
        connect(keyframeTable_, &QTableWidget::currentCellChanged, this,
                [this](int row, int, int, int) {
                    if (row >= 0 && row < static_cast<int>(keyframes_.size())) {
                        selectKeyframe(row, true);
                    }
                });
        connect(videoSink_, &QVideoSink::videoFrameChanged, this, [this](const QVideoFrame& frame) {
            showVideoFrame(frame);
        });
        connect(player_, &QMediaPlayer::playbackStateChanged, this, [this](QMediaPlayer::PlaybackState state) {
            playButton_->setText(state == QMediaPlayer::PlayingState
                                     ? QStringLiteral("Пауза")
                                     : QStringLiteral("Відтворити"));
        });
        connect(player_, &QMediaPlayer::positionChanged, this, [this](qint64 position) {
            if (!positionSlider_->isSliderDown()) {
                positionSlider_->setValue(static_cast<int>(position));
            }
            updateKeyframeEditor(position);
            refreshPreview();
        });
        connect(player_, &QMediaPlayer::durationChanged, this, [this](qint64 duration) {
            positionSlider_->setRange(0, static_cast<int>(std::min<qint64>(duration, 2147483647)));
            initializeDefaultKeyframes();
        });
        connect(positionSlider_, &QSlider::sliderMoved, this, [this](int position) {
            player_->setPosition(position);
        });
        connect(player_, &QMediaPlayer::errorOccurred, this,
                [this](QMediaPlayer::Error, const QString& message) {
                    if (!message.isEmpty()) {
                        statusLabel_->setText(QStringLiteral("Не вдалося відкрити відео: %1").arg(message));
                    }
                });
        connect(exporter_, &QProcess::readyReadStandardOutput, this, [this] {
            readExportProgress();
        });
        connect(exporter_, &QProcess::readyReadStandardError, this, [this] {
            errorOutput_ += QString::fromLocal8Bit(exporter_->readAllStandardError());
            if (errorOutput_.size() > 8000) {
                errorOutput_ = errorOutput_.right(8000);
            }
        });
        connect(exporter_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart && isExporting_) {
                isExporting_ = false;
                setExportUiBusy(false);
                progressBar_->setVisible(false);
                statusLabel_->setText(QStringLiteral("Не вдалося запустити генератор WebM."));
                QMessageBox::critical(
                    this,
                    QStringLiteral("Генератор не знайдено"),
                    QStringLiteral("Переконайтеся, що weirdm_40.exe зібраний поруч із редактором.")
                );
            }
        });
        connect(exporter_, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
                this, [this](int exitCode, QProcess::ExitStatus exitStatus) {
                    finishExport(exitCode, exitStatus);
                });
    }

    void chooseInput() {
        const QString path = QFileDialog::getOpenFileName(
            this,
            QStringLiteral("Вибрати відео"),
            QString(),
            QStringLiteral("Відеофайли (*.mp4 *.webm *.mkv *.mov *.avi *.m4v);;Усі файли (*)")
        );
        if (path.isEmpty()) {
            return;
        }

        player_->stop();
        inputPath_ = path;
        outputPath_.clear();
        sourceSize_ = QSize();
        latestFrame_ = QImage();
        keyframes_.clear();
        selectedKeyframeIndex_ = -1;
        keyframesInitialized_ = false;
        pauseOnFirstFrame_ = true;
        frameItem_->setPixmap(QPixmap());
        populateKeyframeTable(-1);
        inputLabel_->setText(QFileInfo(path).fileName());
        inputLabel_->setToolTip(path);
        outputLabel_->setText(QStringLiteral("Місце збереження не вибрано"));
        outputLabel_->setToolTip(QString());
        geometryLabel_->setText(QStringLiteral("Розмір кадру: завантаження…"));
        player_->setSource(QUrl::fromLocalFile(path));
        playButton_->setEnabled(true);
        statusLabel_->setText(QStringLiteral("Завантажую відео для попереднього перегляду…"));
        updateExportAvailability();
        player_->play();
    }

    void chooseOutput() {
        if (inputPath_.isEmpty()) {
            return;
        }
        const QString suggestedName =
            QFileInfo(inputPath_).completeBaseName() + QStringLiteral("_weirdm.webm");
        QString path = QFileDialog::getSaveFileName(
            this,
            QStringLiteral("Куди зберегти WebM"),
            QFileInfo(inputPath_).absolutePath() + QDir::separator() + suggestedName,
            QStringLiteral("WebM (*.webm)")
        );
        if (path.isEmpty()) {
            return;
        }
        if (QFileInfo(path).suffix().isEmpty()) {
            path += QStringLiteral(".webm");
        }
        if (QFileInfo(path).suffix().compare(QStringLiteral("webm"), Qt::CaseInsensitive) != 0) {
            QMessageBox::warning(
                this,
                QStringLiteral("Потрібен формат WebM"),
                QStringLiteral("Ефект зі змінним розміром кадрів потрібно зберігати у форматі .webm.")
            );
            return;
        }

        outputPath_ = path;
        outputLabel_->setText(QFileInfo(path).fileName());
        outputLabel_->setToolTip(path);
        updateExportAvailability();
    }

    void initializeDimensionControls(const QSize& size) {
        const int evenWidth = video_transform::evenFloor(size.width());
        const int evenHeight = video_transform::evenFloor(size.height());
        const QSignalBlocker blockWidth(widthSpin_);
        const QSignalBlocker blockHeight(heightSpin_);
        widthSpin_->setRange(2, evenWidth);
        heightSpin_->setRange(2, evenHeight);
        widthSpin_->setValue(evenWidth);
        heightSpin_->setValue(evenHeight);
        initializeDefaultKeyframes();
    }

    void initializeDefaultKeyframes() {
        if (keyframesInitialized_ || sourceSize_.isEmpty() || player_->duration() <= 0) {
            return;
        }
        const video_transform::Size source{
            video_transform::evenFloor(sourceSize_.width()),
            video_transform::evenFloor(sourceSize_.height())
        };
        const qint64 duration = player_->duration();
        keyframes_ = {
            {0, source},
            {duration, {source.width, std::min(40, source.height)}}
        };
        keyframesInitialized_ = true;
        selectedKeyframeIndex_ = -1;
        populateKeyframeTable(-1);
        updateKeyframeEditor(player_->position());
        updateExportAvailability();
    }

    video_transform::Interpolation selectedInterpolation() const {
        return interpolationCombo_->currentData().toString() == QStringLiteral("smooth")
            ? video_transform::Interpolation::Smooth
            : video_transform::Interpolation::Linear;
    }

    video_transform::HorizontalAnchor selectedHorizontalAnchor() const {
        const QString value = horizontalAnchorCombo_->currentData().toString();
        if (value == QStringLiteral("left")) {
            return video_transform::HorizontalAnchor::Left;
        }
        if (value == QStringLiteral("right")) {
            return video_transform::HorizontalAnchor::Right;
        }
        return video_transform::HorizontalAnchor::Center;
    }

    video_transform::VerticalAnchor selectedVerticalAnchor() const {
        const QString value = verticalAnchorCombo_->currentData().toString();
        if (value == QStringLiteral("top")) {
            return video_transform::VerticalAnchor::Top;
        }
        if (value == QStringLiteral("bottom")) {
            return video_transform::VerticalAnchor::Bottom;
        }
        return video_transform::VerticalAnchor::Center;
    }

    video_transform::Size sizeAtTime(qint64 positionMs, bool useEditorValues) const {
        if (keyframes_.empty()) {
            return {
                video_transform::evenFloor(sourceSize_.width()),
                video_transform::evenFloor(sourceSize_.height())
            };
        }

        if (useEditorValues && selectedKeyframeIndex_ >= 0 &&
            selectedKeyframeIndex_ < static_cast<int>(keyframes_.size()) &&
            std::abs(keyframes_[selectedKeyframeIndex_].timeMs - positionMs) <= 2) {
            return {
                video_transform::evenFloor(widthSpin_->value()),
                video_transform::evenFloor(heightSpin_->value())
            };
        }

        if (positionMs <= keyframes_.front().timeMs) {
            return keyframes_.front().size;
        }
        if (positionMs >= keyframes_.back().timeMs) {
            return keyframes_.back().size;
        }
        for (size_t i = 1; i < keyframes_.size(); ++i) {
            if (positionMs <= keyframes_[i].timeMs) {
                const EditorKeyframe& from = keyframes_[i - 1];
                const EditorKeyframe& to = keyframes_[i];
                const double progress = static_cast<double>(positionMs - from.timeMs) /
                                        static_cast<double>(to.timeMs - from.timeMs);
                return video_transform::interpolate(from.size, to.size, progress, selectedInterpolation());
            }
        }
        return keyframes_.back().size;
    }

    int nearestKeyframe(qint64 positionMs) const {
        constexpr qint64 toleranceMs = 35;
        int nearest = -1;
        qint64 nearestDistance = toleranceMs + 1;
        for (size_t i = 0; i < keyframes_.size(); ++i) {
            const qint64 distance = std::abs(keyframes_[i].timeMs - positionMs);
            if (distance < nearestDistance) {
                nearest = static_cast<int>(i);
                nearestDistance = distance;
            }
        }
        return nearest;
    }

    int exactKeyframe(qint64 positionMs) const {
        for (size_t i = 0; i < keyframes_.size(); ++i) {
            if (std::abs(keyframes_[i].timeMs - positionMs) <= 2) {
                return static_cast<int>(i);
            }
        }
        return -1;
    }

    QString formatTime(qint64 milliseconds) const {
        const qint64 hours = milliseconds / 3600000;
        const qint64 minutes = (milliseconds / 60000) % 60;
        const qint64 seconds = (milliseconds / 1000) % 60;
        const qint64 millis = milliseconds % 1000;
        return QStringLiteral("%1:%2:%3.%4")
            .arg(hours, 2, 10, QLatin1Char('0'))
            .arg(minutes, 2, 10, QLatin1Char('0'))
            .arg(seconds, 2, 10, QLatin1Char('0'))
            .arg(millis, 3, 10, QLatin1Char('0'));
    }

    void populateKeyframeTable(int selectedIndex) {
        const QSignalBlocker blocker(keyframeTable_);
        keyframeTable_->setRowCount(static_cast<int>(keyframes_.size()));
        for (size_t i = 0; i < keyframes_.size(); ++i) {
            const EditorKeyframe& keyframe = keyframes_[i];
            auto* timeItem = new QTableWidgetItem(formatTime(keyframe.timeMs));
            auto* widthItem = new QTableWidgetItem(QString::number(keyframe.size.width));
            auto* heightItem = new QTableWidgetItem(QString::number(keyframe.size.height));
            timeItem->setTextAlignment(Qt::AlignCenter);
            widthItem->setTextAlignment(Qt::AlignCenter);
            heightItem->setTextAlignment(Qt::AlignCenter);
            keyframeTable_->setItem(static_cast<int>(i), 0, timeItem);
            keyframeTable_->setItem(static_cast<int>(i), 1, widthItem);
            keyframeTable_->setItem(static_cast<int>(i), 2, heightItem);
        }
        if (selectedIndex >= 0 && selectedIndex < static_cast<int>(keyframes_.size())) {
            keyframeTable_->selectRow(selectedIndex);
        } else {
            keyframeTable_->clearSelection();
        }
        updateKeyframeButtons();
    }

    void updateKeyframeButtons() {
        const bool available = keyframesInitialized_ && !isExporting_;
        addKeyframeButton_->setEnabled(available);
        updateKeyframeButton_->setEnabled(available && selectedKeyframeIndex_ >= 0);
        deleteKeyframeButton_->setEnabled(available && selectedKeyframeIndex_ >= 0 &&
                                          keyframes_.size() > 1);
    }

    void selectKeyframe(int index, bool seek) {
        if (index < 0 || index >= static_cast<int>(keyframes_.size())) {
            return;
        }
        selectedKeyframeIndex_ = index;
        populateKeyframeTable(index);
        {
            const QSignalBlocker blockWidth(widthSpin_);
            const QSignalBlocker blockHeight(heightSpin_);
            widthSpin_->setValue(keyframes_[index].size.width);
            heightSpin_->setValue(keyframes_[index].size.height);
        }
        if (seek) {
            player_->setPosition(keyframes_[index].timeMs);
        }
        refreshPreview();
    }

    void updateKeyframeEditor(qint64 positionMs) {
        if (!keyframesInitialized_) {
            return;
        }
        const int nearest = nearestKeyframe(positionMs);
        if (nearest >= 0) {
            selectedKeyframeIndex_ = nearest;
            const QSignalBlocker blocker(keyframeTable_);
            keyframeTable_->selectRow(nearest);
        } else {
            selectedKeyframeIndex_ = -1;
            const QSignalBlocker blocker(keyframeTable_);
            keyframeTable_->clearSelection();
        }

        const video_transform::Size size = nearest >= 0
            ? keyframes_[nearest].size
            : sizeAtTime(positionMs, false);
        const QSignalBlocker blockWidth(widthSpin_);
        const QSignalBlocker blockHeight(heightSpin_);
        widthSpin_->setValue(size.width);
        heightSpin_->setValue(size.height);
        updateKeyframeButtons();
    }

    void addKeyframe() {
        if (!keyframesInitialized_) {
            return;
        }
        const qint64 position = std::clamp<qint64>(player_->position(), 0, player_->duration());
        const int existing = exactKeyframe(position);
        if (existing >= 0) {
            selectKeyframe(existing, true);
            statusLabel_->setText(QStringLiteral("Точка вже є поруч. Змініть її через «Оновити вибрану»."));
            return;
        }

        const EditorKeyframe keyframe{
            position,
            {video_transform::evenFloor(widthSpin_->value()),
             video_transform::evenFloor(heightSpin_->value())}
        };
        const auto insertion = std::lower_bound(
            keyframes_.begin(), keyframes_.end(), position,
            [](const EditorKeyframe& item, qint64 time) { return item.timeMs < time; }
        );
        const int index = static_cast<int>(std::distance(keyframes_.begin(), insertion));
        keyframes_.insert(insertion, keyframe);
        populateKeyframeTable(index);
        selectKeyframe(index, true);
        statusLabel_->setText(QStringLiteral("Ключову точку додано на %1.").arg(formatTime(position)));
    }

    void updateSelectedKeyframe() {
        if (selectedKeyframeIndex_ < 0 ||
            selectedKeyframeIndex_ >= static_cast<int>(keyframes_.size())) {
            return;
        }
        EditorKeyframe& keyframe = keyframes_[selectedKeyframeIndex_];
        keyframe.size = {
            video_transform::evenFloor(widthSpin_->value()),
            video_transform::evenFloor(heightSpin_->value())
        };
        const int index = selectedKeyframeIndex_;
        populateKeyframeTable(index);
        refreshPreview();
        statusLabel_->setText(QStringLiteral("Ключову точку оновлено."));
    }

    void deleteSelectedKeyframe() {
        if (selectedKeyframeIndex_ < 0 ||
            selectedKeyframeIndex_ >= static_cast<int>(keyframes_.size()) ||
            keyframes_.size() <= 1) {
            return;
        }
        keyframes_.erase(keyframes_.begin() + selectedKeyframeIndex_);
        selectedKeyframeIndex_ = -1;
        populateKeyframeTable(-1);
        updateKeyframeEditor(player_->position());
        refreshPreview();
        statusLabel_->setText(QStringLiteral("Ключову точку видалено."));
    }

    void showVideoFrame(const QVideoFrame& frame) {
        const QImage image = frame.toImage();
        if (image.isNull()) {
            return;
        }

        latestFrame_ = image;
        if (sourceSize_ != image.size()) {
            sourceSize_ = image.size();
            scene_->setSceneRect(QRectF(QPointF(0, 0), QSizeF(sourceSize_)));
            if (!keyframesInitialized_) {
                initializeDimensionControls(sourceSize_);
            }
            preview_->fitInView(scene_->sceneRect(), Qt::KeepAspectRatio);
            updateExportAvailability();
        }

        qint64 position = player_->position();
        if (frame.startTime() >= 0) {
            position = frame.startTime() / 1000;
        }
        updateKeyframeEditor(position);
        renderPreview(image, position);

        if (pauseOnFirstFrame_) {
            pauseOnFirstFrame_ = false;
            player_->pause();
        }
    }

    void renderPreview(const QImage& image, qint64 positionMs) {
        if (image.isNull()) {
            return;
        }
        video_transform::Size current = sizeAtTime(positionMs, true);
        current.width = std::min(current.width, video_transform::evenFloor(image.width()));
        current.height = std::min(current.height, video_transform::evenFloor(image.height()));
        const int cropX = video_transform::cropOffset(
            video_transform::evenFloor(image.width()), current.width, selectedHorizontalAnchor());
        const int cropY = video_transform::cropOffset(
            video_transform::evenFloor(image.height()), current.height, selectedVerticalAnchor());

        const QImage cropped = image.copy(cropX, cropY, current.width, current.height);
        frameItem_->setPixmap(QPixmap::fromImage(cropped));
        frameItem_->setPos(0, 0);
        geometryLabel_->setText(
            QStringLiteral("Розмір кадру зараз: %1 × %2 px")
                .arg(current.width)
                .arg(current.height)
        );
    }

    void refreshPreview() {
        if (!latestFrame_.isNull()) {
            renderPreview(latestFrame_, player_->position());
        }
    }

    void updateExportAvailability() {
        exportButton_->setEnabled(!isExporting_ && !inputPath_.isEmpty() &&
                                  !outputPath_.isEmpty() && keyframesInitialized_);
    }

    QString serializeKeyframes() const {
        QStringList serialized;
        for (const EditorKeyframe& keyframe : keyframes_) {
            serialized << QStringLiteral("%1,%2,%3")
                .arg(keyframe.timeMs)
                .arg(keyframe.size.width)
                .arg(keyframe.size.height);
        }
        return serialized.join(QLatin1Char(';'));
    }

    void startExport() {
        if (inputPath_.isEmpty() || !keyframesInitialized_ || keyframes_.empty()) {
            return;
        }
        if (outputPath_.isEmpty()) {
            chooseOutput();
            if (outputPath_.isEmpty()) {
                return;
            }
        }

        const QString inputAbsolute = QDir::cleanPath(QFileInfo(inputPath_).absoluteFilePath());
        const QString outputAbsolute = QDir::cleanPath(QFileInfo(outputPath_).absoluteFilePath());
        if (inputAbsolute.compare(outputAbsolute, Qt::CaseInsensitive) == 0) {
            QMessageBox::warning(
                this,
                QStringLiteral("Перевірте шлях"),
                QStringLiteral("Вихідний файл не може перезаписувати оригінальне відео.")
            );
            return;
        }

        QString backend = QDir(QCoreApplication::applicationDirPath())
                              .filePath(QStringLiteral("weirdm_40.exe"));
        if (!QFileInfo::exists(backend)) {
            backend = QStandardPaths::findExecutable(QStringLiteral("weirdm_40.exe"));
        }
        if (backend.isEmpty()) {
            QMessageBox::critical(
                this,
                QStringLiteral("Генератор не знайдено"),
                QStringLiteral("Зберіть weirdm_40.exe поруч із редактором.")
            );
            return;
        }
        if (QStandardPaths::findExecutable(QStringLiteral("ffmpeg")).isEmpty() ||
            QStandardPaths::findExecutable(QStringLiteral("ffprobe")).isEmpty()) {
            QMessageBox::critical(
                this,
                QStringLiteral("FFmpeg не знайдено"),
                QStringLiteral("Для експорту потрібні ffmpeg.exe та ffprobe.exe у системній змінній PATH.")
            );
            return;
        }

        const QStringList arguments{
            inputPath_,
            outputPath_,
            horizontalAnchorCombo_->currentData().toString(),
            verticalAnchorCombo_->currentData().toString(),
            interpolationCombo_->currentData().toString(),
            QString::number(player_->duration()),
            serializeKeyframes()
        };

        player_->pause();
        progressBuffer_.clear();
        errorOutput_.clear();
        isExporting_ = true;
        progressBar_->setValue(0);
        progressBar_->setVisible(true);
        setExportUiBusy(true);
        statusLabel_->setText(QStringLiteral("Створюю WebM за ключовими точками…"));
        exporter_->setProgram(backend);
        exporter_->setArguments(arguments);
        exporter_->start();
    }

    void setExportUiBusy(bool busy) {
        openButton_->setEnabled(!busy);
        saveButton_->setEnabled(!busy);
        playButton_->setEnabled(!busy && !inputPath_.isEmpty());
        interpolationCombo_->setEnabled(!busy);
        widthSpin_->setEnabled(!busy && keyframesInitialized_);
        heightSpin_->setEnabled(!busy && keyframesInitialized_);
        horizontalAnchorCombo_->setEnabled(!busy);
        verticalAnchorCombo_->setEnabled(!busy);
        keyframeTable_->setEnabled(!busy);
        addKeyframeButton_->setEnabled(!busy && keyframesInitialized_);
        updateKeyframeButton_->setEnabled(!busy && selectedKeyframeIndex_ >= 0);
        deleteKeyframeButton_->setEnabled(!busy && selectedKeyframeIndex_ >= 0 &&
                                          keyframes_.size() > 1);
        exportButton_->setEnabled(!busy && !inputPath_.isEmpty() &&
                                  !outputPath_.isEmpty() && keyframesInitialized_);
    }

    void readExportProgress() {
        progressBuffer_ += QString::fromLocal8Bit(exporter_->readAllStandardOutput());
        int newline = -1;
        while ((newline = progressBuffer_.indexOf(QLatin1Char('\n'))) >= 0) {
            const QString line = progressBuffer_.left(newline).trimmed();
            progressBuffer_.remove(0, newline + 1);
            if (line.startsWith(QStringLiteral("PROGRESS="))) {
                bool ok = false;
                const int value = line.mid(QStringLiteral("PROGRESS=").size()).toInt(&ok);
                if (ok) {
                    progressBar_->setValue(std::clamp(value, 0, 100));
                }
            } else if (line.startsWith(QStringLiteral("Input:"))) {
                statusLabel_->setText(QStringLiteral("Обробляю кадри за ключовими точками…"));
            }
        }
    }

    void removePartialOutput() {
        if (QFileInfo::exists(outputPath_) && !QFile::remove(outputPath_)) {
            errorOutput_ += QStringLiteral("\nНе вдалося видалити неповний вихідний файл.");
        }
    }

    void finishExport(int exitCode, QProcess::ExitStatus exitStatus) {
        if (!isExporting_) {
            return;
        }
        isExporting_ = false;
        setExportUiBusy(false);
        progressBar_->setVisible(false);

        const QFileInfo outputInfo(outputPath_);
        if (exitStatus == QProcess::NormalExit && exitCode == 0 &&
            outputInfo.exists() && outputInfo.size() > 0) {
            statusLabel_->setText(QStringLiteral("Готово: %1").arg(outputInfo.fileName()));
            QMessageBox::information(
                this,
                QStringLiteral("Експорт завершено"),
                QStringLiteral("WebM зі змінним розміром кадрів збережено:\n%1").arg(outputPath_)
            );
            return;
        }

        removePartialOutput();
        QString details = errorOutput_.trimmed();
        if (details.isEmpty()) {
            details = QStringLiteral("Генератор завершився з кодом %1.").arg(exitCode);
        }
        statusLabel_->setText(QStringLiteral("Не вдалося створити WebM."));
        QMessageBox::critical(
            this,
            QStringLiteral("Помилка експорту"),
            QStringLiteral("Не вдалося створити WebM.\n\n%1").arg(details)
        );
    }
};

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    VideoEditor editor;
    editor.show();
    return app.exec();
}
