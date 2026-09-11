#include "mainwindow.h"
#include "worldview.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFileDialog>
#include <QMessageBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QImageWriter>
#include <QDir>
#include <QWheelEvent>
#include <QSplitter>
#include <QGroupBox>
#include <QAction>
#include <QMenuBar>
#include <QPushButton>
#include <QStyle>
#include <QApplication>
#include <QPainter>
#include <QScreen>
#include <QRegularExpression>
#include <QDebug>

// ============================================================
// ZoomScrollArea implementation
// ============================================================

ZoomScrollArea::ZoomScrollArea(QWidget *parent)
    : QScrollArea(parent)
    , m_zoomLevel(1.0)
    , m_imageLabel(nullptr)
{
    setWidgetResizable(false);
    setAlignment(Qt::AlignCenter);
    setBackgroundRole(QPalette::Dark);
}

void ZoomScrollArea::setOriginalImage(const QImage &image)
{
    m_originalImage = image.copy();
    applyZoom();
}

void ZoomScrollArea::setZoomLevel(double level)
{
    m_zoomLevel = qBound(0.05, level, 32.0);
    applyZoom();
}

void ZoomScrollArea::applyZoom()
{
    if (m_originalImage.isNull()) return;
    if (!widget()) return;

    QLabel *label = qobject_cast<QLabel*>(widget());
    if (!label) return;

    QSize scaledSize(
        qRound(m_originalImage.width() * m_zoomLevel),
        qRound(m_originalImage.height() * m_zoomLevel)
    );

    if (scaledSize.width() < 1) scaledSize.setWidth(1);
    if (scaledSize.height() < 1) scaledSize.setHeight(1);

    QImage scaled = m_originalImage.scaled(scaledSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    label->setPixmap(QPixmap::fromImage(scaled));
    label->resize(scaledSize);
}

void ZoomScrollArea::fitToImage(const QImage &image)
{
    if (image.isNull()) return;
    if (!widget()) return;

    m_originalImage = image.copy();

    QSize viewportSize = viewport()->size();
    double scaleX = (double)viewportSize.width() / image.width();
    double scaleY = (double)viewportSize.height() / image.height();
    m_zoomLevel = qMin(scaleX, scaleY) * 0.95;

    applyZoom();
}

void ZoomScrollArea::fitToWindow()
{
    if (m_originalImage.isNull()) return;
    fitToImage(m_originalImage);
}

void ZoomScrollArea::wheelEvent(QWheelEvent *event)
{
    if (event->modifiers() & Qt::ControlModifier) {
        double factor = (event->angleDelta().y() > 0) ? 1.15 : 1.0 / 1.15;
        setZoomLevel(m_zoomLevel * factor);
        event->accept();
    } else {
        QScrollArea::wheelEvent(event);
    }
}

// ============================================================
// MainWindow implementation
// ============================================================

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , m_currentFrame(0)
    , m_zoomLevel(1.0)
    , m_isPlaying(false)
    , m_isDarkTheme(true)
{
    // Initialize localization
    QString sysLang = QLocale::system().name();
    if (sysLang.startsWith("zh")) {
        Localization::instance().loadLanguage("zh");
    } else {
        Localization::instance().loadLanguage("en");
    }

    setWindowTitle(L("app_title"));
    resize(1200, 800);
    setAcceptDrops(true);

    setupUI();
    setupToolBar();
    setupMenuBar();
    setupConnections();
    applyTheme(m_isDarkTheme);
}

MainWindow::~MainWindow()
{
}

void MainWindow::setupUI()
{
    // Central widget with splitter layout
    QSplitter *mainSplitter = new QSplitter(Qt::Horizontal, this);
    setCentralWidget(mainSplitter);

    // === Left panel: File list ===
    QWidget *leftPanel = new QWidget(this);
    QVBoxLayout *leftLayout = new QVBoxLayout(leftPanel);
    leftLayout->setContentsMargins(4, 4, 4, 4);

    QLabel *fileListLabel = new QLabel(L("file_list"), leftPanel);
    fileListLabel->setAlignment(Qt::AlignCenter);
    leftLayout->addWidget(fileListLabel);
    m_fileListLabel = fileListLabel;

    m_fileList = new QListWidget(leftPanel);
    m_fileList->setMinimumWidth(180);
    m_fileList->setMaximumWidth(300);
    m_fileList->setIconSize(QSize(16, 16));
    leftLayout->addWidget(m_fileList);

    mainSplitter->addWidget(leftPanel);

    // === Center panel: Preview (hint / image / 3D world) ===
    QWidget *centerPanel = new QWidget(this);
    QVBoxLayout *centerLayout = new QVBoxLayout(centerPanel);
    centerLayout->setContentsMargins(4, 4, 4, 4);

    m_previewStack = new QStackedWidget(centerPanel);

    // page 0: 空态提示 (独立 QLabel, 不受滚动区影响, 保证文字可见)
    m_hintLabel = new QLabel(L("drag_hint"), m_previewStack);
    m_hintLabel->setObjectName("hintLabel");
    m_hintLabel->setAlignment(Qt::AlignCenter);
    m_hintLabel->setWordWrap(true);
    m_previewStack->addWidget(m_hintLabel);

    // page 1: 图像预览 (可缩放滚动)
    m_imageLabel = new QLabel(m_previewStack);
    m_imageLabel->setAlignment(Qt::AlignCenter);
    m_imageLabel->setMinimumSize(400, 300);

    m_scrollArea = new ZoomScrollArea(m_previewStack);
    m_scrollArea->setWidget(m_imageLabel);
    m_previewStack->addWidget(m_scrollArea);

    // page 2: 3D 世界 (直接嵌入预览区渲染, 不再是独立窗口)
    m_worldPage = new QWidget(m_previewStack);
    m_worldLayout = new QVBoxLayout(m_worldPage);
    m_worldLayout->setContentsMargins(0, 0, 0, 0);
    m_worldLayout->setSpacing(6);

    QHBoxLayout *worldBar = new QHBoxLayout();
    worldBar->setContentsMargins(0, 0, 0, 0);
    m_worldResetBtn = new QPushButton(L("world_reset"), m_worldPage);
    m_worldWireBtn  = new QPushButton(L("world_wireframe"), m_worldPage);
    m_worldWireBtn->setCheckable(true);
    m_worldSelBtn   = new QPushButton(L("world_selected_only"), m_worldPage);
    m_worldSelBtn->setCheckable(true);
    m_worldSelBtn->setChecked(true);
    worldBar->addWidget(m_worldResetBtn);
    worldBar->addWidget(m_worldWireBtn);
    worldBar->addWidget(m_worldSelBtn);
    worldBar->addStretch(1);
    m_worldLayout->addLayout(worldBar);
    // 实际渲染控件在加载 .3D 模型时创建 (见 populateModelList)

    m_previewStack->addWidget(m_worldPage);

    centerLayout->addWidget(m_previewStack, 1);

    // === Bottom animation controls ===
    m_animWidget = new QWidget(this);
    QHBoxLayout *animLayout = new QHBoxLayout(m_animWidget);
    animLayout->setContentsMargins(8, 4, 8, 4);

    m_playPauseBtn = new QPushButton(L("play"), m_animWidget);
    m_playPauseBtn->setMaximumWidth(96);
    m_playPauseBtn->setEnabled(false);
    animLayout->addWidget(m_playPauseBtn);

    m_stopBtn = new QPushButton(L("stop"), m_animWidget);
    m_stopBtn->setMaximumWidth(96);
    m_stopBtn->setEnabled(false);
    animLayout->addWidget(m_stopBtn);

    m_frameSlider = new QSlider(Qt::Horizontal, m_animWidget);
    m_frameSlider->setRange(0, 0);
    m_frameSlider->setEnabled(false);
    animLayout->addWidget(m_frameSlider, 1);

    m_frameLabel = new QLabel("0 / 0", m_animWidget);
    m_frameLabel->setMinimumWidth(100);
    animLayout->addWidget(m_frameLabel);

    centerLayout->addWidget(m_animWidget);

    mainSplitter->addWidget(centerPanel);

    // === Right panel: Info ===
    QWidget *rightPanel = new QWidget(this);
    QVBoxLayout *rightLayout = new QVBoxLayout(rightPanel);
    rightLayout->setContentsMargins(4, 4, 4, 4);

    QLabel *infoLabel = new QLabel(L("texture_info"), rightPanel);
    infoLabel->setAlignment(Qt::AlignCenter);
    rightLayout->addWidget(infoLabel);

    m_infoPanel = new QTextEdit(rightPanel);
    m_infoPanel->setReadOnly(true);
    m_infoPanel->setMinimumWidth(200);
    m_infoPanel->setMaximumWidth(320);
    rightLayout->addWidget(m_infoPanel);

    mainSplitter->addWidget(rightPanel);

    // Set splitter sizes
    mainSplitter->setSizes(QList<int>{200, 700, 280});

    // Animation timer
    m_animTimer = new QTimer(this);
    m_animTimer->setInterval(ANIM_INTERVAL_MS);
}

void MainWindow::setupToolBar()
{
    m_toolBar = addToolBar("Toolbar");
    m_toolBar->setMovable(false);
    // 现代纯文字工具栏 (不使用图标)
    m_toolBar->setToolButtonStyle(Qt::ToolButtonTextOnly);

    // 品牌标题
    QLabel *brand = new QLabel("BeachLattice", m_toolBar);
    brand->setObjectName("brandLabel");
    brand->setAlignment(Qt::AlignVCenter);
    m_toolBar->addWidget(brand);
    m_toolBar->addSeparator();

    m_openFileAct = m_toolBar->addAction(L("open_file"));
    m_openFileAct->setToolTip(L("open_file"));

    m_openDirAct  = m_toolBar->addAction(L("open_directory"));
    m_openDirAct->setToolTip(L("open_directory"));

    m_toolBar->addSeparator();

    m_zoomInAct   = m_toolBar->addAction(L("zoom_in"));
    m_zoomInAct->setToolTip(L("zoom_in"));

    m_zoomOutAct  = m_toolBar->addAction(L("zoom_out"));
    m_zoomOutAct->setToolTip(L("zoom_out"));

    m_fitWindowAct = m_toolBar->addAction(L("fit_window"));
    m_fitWindowAct->setToolTip(L("fit_window"));

    m_toolBar->addSeparator();

    m_exportPngAct = m_toolBar->addAction(L("export_png"));
    m_exportPngAct->setToolTip(L("export_png"));
}

void MainWindow::setupMenuBar()
{
    QMenuBar *menuBar = this->menuBar();

    // File menu
    m_fileMenu = menuBar->addMenu(L("menu_file"));
    m_fileMenu->addAction(m_openFileAct);
    m_fileMenu->addAction(m_openDirAct);
    m_fileMenu->addSeparator();
    m_fileMenu->addAction(m_exportPngAct);
    m_fileMenu->addSeparator();
    m_exitAct = m_fileMenu->addAction(L("exit"));
    connect(m_exitAct, &QAction::triggered, this, &QMainWindow::close);

    // View menu
    m_viewMenu = menuBar->addMenu(L("menu_view"));
    m_viewMenu->addAction(m_zoomInAct);
    m_viewMenu->addAction(m_zoomOutAct);
    m_viewMenu->addAction(m_fitWindowAct);

    // Theme submenu
    m_themeMenu = m_viewMenu->addMenu(L("theme"));
    m_themeDarkAct = m_themeMenu->addAction(L("theme_dark"));
    m_themeLightAct = m_themeMenu->addAction(L("theme_light"));
    m_themeDarkAct->setCheckable(true);
    m_themeLightAct->setCheckable(true);
    m_themeDarkAct->setChecked(m_isDarkTheme);
    m_themeLightAct->setChecked(!m_isDarkTheme);

    // Language submenu (语言名以各自母语显示, 不随界面语言变化)
    m_langMenu = m_viewMenu->addMenu(L("language"));
    m_langEnAct = m_langMenu->addAction("English");
    m_langZhAct = m_langMenu->addAction("\u4e2d\u6587");
    m_langEnAct->setCheckable(true);
    m_langZhAct->setCheckable(true);
    if (Localization::instance().currentLanguage().startsWith("zh")) {
        m_langZhAct->setChecked(true);
    } else {
        m_langEnAct->setChecked(true);
    }

    // Help menu
    m_helpMenu = menuBar->addMenu(L("menu_help"));
    m_aboutAct = m_helpMenu->addAction(L("about"));
}

void MainWindow::setupConnections()
{
    connect(m_openFileAct, &QAction::triggered, this, &MainWindow::onOpenFile);
    connect(m_openDirAct,  &QAction::triggered, this, &MainWindow::onOpenDirectory);
    connect(m_zoomInAct,   &QAction::triggered, this, &MainWindow::onZoomIn);
    connect(m_zoomOutAct,  &QAction::triggered, this, &MainWindow::onZoomOut);
    connect(m_fitWindowAct, &QAction::triggered, this, &MainWindow::onFitToWindow);
    connect(m_exportPngAct, &QAction::triggered, this, &MainWindow::onExportPng);
    connect(m_worldResetBtn, &QPushButton::clicked, this, &MainWindow::onWorldReset);
    connect(m_worldWireBtn, &QPushButton::toggled, this, &MainWindow::onWorldWireToggled);
    connect(m_worldSelBtn, &QPushButton::toggled, this, &MainWindow::onWorldSelToggled);

    connect(m_fileList, &QListWidget::itemClicked, this, &MainWindow::onFileItemClicked);
    connect(m_fileList, &QListWidget::itemDoubleClicked, this, &MainWindow::onFileItemDoubleClicked);

    connect(m_playPauseBtn, &QPushButton::clicked, this, &MainWindow::onPlayPause);
    connect(m_stopBtn, &QPushButton::clicked, this, &MainWindow::onStop);
    connect(m_frameSlider, &QSlider::valueChanged, this, &MainWindow::onFrameChanged);
    connect(m_animTimer, &QTimer::timeout, this, &MainWindow::onAnimationTick);

    connect(m_themeDarkAct, &QAction::triggered, this, &MainWindow::onThemeDark);
    connect(m_themeLightAct, &QAction::triggered, this, &MainWindow::onThemeLight);
    connect(m_langEnAct, &QAction::triggered, this, &MainWindow::onLanguageEnglish);
    connect(m_langZhAct, &QAction::triggered, this, &MainWindow::onLanguageChinese);
    connect(m_aboutAct, &QAction::triggered, this, &MainWindow::onAbout);
}

void MainWindow::applyTheme(bool dark)
{
    m_isDarkTheme = dark;
    m_themeDarkAct->setChecked(dark);
    m_themeLightAct->setChecked(!dark);

    // 现代化主题: 低饱和底色 + 柔和圆角 + 主色点缀。
    // 全局字体 (方正楷体) 由 main() 经 QApplication::setFont 设置,
    // 样式表不覆盖 font-family/font-size, 保证楷体全局生效。
    if (dark) {
        QString style = R"(
            QMainWindow, QWidget { background-color: #12151d; color: #e4e9f2; }
            QMenuBar { background-color: #171c26; color: #e4e9f2; border-bottom: 1px solid #232b3a; padding: 2px; }
            QMenuBar::item { padding: 5px 12px; border-radius: 6px; }
            QMenuBar::item:selected { background-color: #24304a; }
            QMenu { background-color: #181d27; color: #e4e9f2; border: 1px solid #2c3648; border-radius: 10px; padding: 6px; }
            QMenu::item { padding: 7px 26px 7px 14px; border-radius: 6px; }
            QMenu::item:selected { background-color: #24304a; }
            QMenu::separator { height: 1px; background: #2c3648; margin: 5px 10px; }
            QToolBar {
                background: #171c26; border-bottom: 1px solid #232b3a;
                spacing: 4px; padding: 6px 10px;
            }
            QLabel#brandLabel { font-size: 17px; font-weight: bold; color: #4da3ff; padding: 0 14px 0 2px; }
            QLabel#hintLabel { color: #9aa6bb; font-size: 15px; }
            QToolButton {
                background-color: transparent; color: #cfd7e4;
                border: none; border-radius: 8px; padding: 7px 12px;
            }
            QToolButton:hover { background-color: #212a3a; color: #ffffff; }
            QToolButton:pressed { background-color: #4da3ff; color: #ffffff; }
            QListWidget {
                background-color: #181d27; color: #d9e0ec;
                border: 1px solid #232b3a; border-radius: 10px; outline: none; padding: 4px;
            }
            QListWidget::item { padding: 7px 9px; border-radius: 6px; margin: 1px 0; }
            QListWidget::item:selected { background-color: #2a4d7f; color: #ffffff; }
            QListWidget::item:hover { background-color: #212a3a; }
            QScrollArea { background-color: #0d1016; border: 1px solid #232b3a; border-radius: 10px; }
            QLabel { color: #e4e9f2; background-color: transparent; }
            QTextEdit {
                background-color: #181d27; color: #c4cede;
                border: 1px solid #232b3a; border-radius: 10px; padding: 8px;
                font-family: "Consolas", "Courier New", monospace; font-size: 12px;
            }
            QSlider::groove:horizontal { background: #2c3648; height: 5px; border-radius: 3px; }
            QSlider::sub-page:horizontal { background: #3a6fb0; border-radius: 3px; }
            QSlider::handle:horizontal { background: #4da3ff; width: 16px; height: 16px; margin: -6px 0; border-radius: 8px; }
            QSlider::handle:horizontal:hover { background: #7bbcff; }
            QPushButton {
                background-color: #212836; color: #d9e0ec;
                border: 1px solid #2c3648; border-radius: 8px; padding: 7px 18px;
            }
            QPushButton:hover { background-color: #2a3346; border: 1px solid #4da3ff; }
            QPushButton:pressed { background-color: #4da3ff; color: #ffffff; }
            QPushButton:checked { background-color: #2a4d7f; color: #ffffff; border: 1px solid #4da3ff; }
            QPushButton:disabled { background-color: #1a1f29; color: #4d5566; }
            QStatusBar { background-color: #171c26; color: #7c879c; border-top: 1px solid #232b3a; }
            QSplitter::handle { background-color: #232b3a; width: 2px; }
            QGroupBox { border: 1px solid #232b3a; border-radius: 10px; margin-top: 10px; padding-top: 14px; color: #e4e9f2; }
            QGroupBox::title { subcontrol-origin: margin; left: 12px; padding: 0 6px; }
            QToolTip { background-color: #212836; color: #e4e9f2; border: 1px solid #2c3648; padding: 4px 8px; }
        )";
        setStyleSheet(style);
        m_scrollArea->setBackgroundRole(QPalette::Dark);
    } else {
        QString style = R"(
            QMainWindow, QWidget { background-color: #f6f7f9; color: #262c38; }
            QMenuBar { background-color: #ffffff; color: #262c38; border-bottom: 1px solid #e3e8f0; padding: 2px; }
            QMenuBar::item { padding: 5px 12px; border-radius: 6px; }
            QMenuBar::item:selected { background-color: #e8effc; }
            QMenu { background-color: #ffffff; color: #262c38; border: 1px solid #dde3ec; border-radius: 10px; padding: 6px; }
            QMenu::item { padding: 7px 26px 7px 14px; border-radius: 6px; }
            QMenu::item:selected { background-color: #e8effc; }
            QMenu::separator { height: 1px; background: #e3e8f0; margin: 5px 10px; }
            QToolBar {
                background: #ffffff; border-bottom: 1px solid #e3e8f0;
                spacing: 4px; padding: 6px 10px;
            }
            QLabel#brandLabel { font-size: 17px; font-weight: bold; color: #2f6fed; padding: 0 14px 0 2px; }
            QLabel#hintLabel { color: #667085; font-size: 15px; }
            QToolButton {
                background-color: transparent; color: #3a4354;
                border: none; border-radius: 8px; padding: 7px 12px;
            }
            QToolButton:hover { background-color: #eef1f6; color: #1a1f29; }
            QToolButton:pressed { background-color: #2f6fed; color: #ffffff; }
            QListWidget {
                background-color: #ffffff; color: #2f3746;
                border: 1px solid #dde3ec; border-radius: 10px; outline: none; padding: 4px;
            }
            QListWidget::item { padding: 7px 9px; border-radius: 6px; margin: 1px 0; }
            QListWidget::item:selected { background-color: #2f6fed; color: #ffffff; }
            QListWidget::item:hover { background-color: #f0f3f9; }
            QScrollArea { background-color: #eceff4; border: 1px solid #dde3ec; border-radius: 10px; }
            QLabel { color: #262c38; background-color: transparent; }
            QTextEdit {
                background-color: #ffffff; color: #2f3746;
                border: 1px solid #dde3ec; border-radius: 10px; padding: 8px;
                font-family: "Consolas", "Courier New", monospace; font-size: 12px;
            }
            QSlider::groove:horizontal { background: #dde3ec; height: 5px; border-radius: 3px; }
            QSlider::sub-page:horizontal { background: #a8c2f4; border-radius: 3px; }
            QSlider::handle:horizontal { background: #2f6fed; width: 16px; height: 16px; margin: -6px 0; border-radius: 8px; }
            QSlider::handle:horizontal:hover { background: #1f5fce; }
            QPushButton {
                background-color: #ffffff; color: #2f3746;
                border: 1px solid #dde3ec; border-radius: 8px; padding: 7px 18px;
            }
            QPushButton:hover { background-color: #eef1f6; border: 1px solid #2f6fed; }
            QPushButton:pressed { background-color: #2f6fed; color: #ffffff; }
            QPushButton:checked { background-color: #dbe7fd; color: #1f4fa0; border: 1px solid #2f6fed; }
            QPushButton:disabled { background-color: #f2f4f8; color: #9aa3b2; }
            QStatusBar { background-color: #ffffff; color: #6b7280; border-top: 1px solid #e3e8f0; }
            QSplitter::handle { background-color: #e3e8f0; width: 2px; }
            QGroupBox { border: 1px solid #dde3ec; border-radius: 10px; margin-top: 10px; padding-top: 14px; color: #262c38; }
            QGroupBox::title { subcontrol-origin: margin; left: 12px; padding: 0 6px; }
            QToolTip { background-color: #ffffff; color: #262c38; border: 1px solid #dde3ec; padding: 4px 8px; }
        )";
        setStyleSheet(style);
        m_scrollArea->setBackgroundRole(QPalette::Light);
    }
}

// 预览区三态: 空提示 / 图像 / 3D 世界
void MainWindow::showHint(const QString &text)
{
    m_hintLabel->setText(text);
    m_previewStack->setCurrentIndex(PAGE_HINT);
    if (m_animWidget) m_animWidget->setVisible(true);
}

void MainWindow::showImage()
{
    m_previewStack->setCurrentIndex(PAGE_IMAGE);
    if (m_animWidget) m_animWidget->setVisible(true);
}

void MainWindow::showWorld()
{
    m_previewStack->setCurrentIndex(PAGE_WORLD);
    if (m_animWidget) m_animWidget->setVisible(false);
}


void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
    }
}

void MainWindow::dropEvent(QDropEvent *event)
{
    const QList<QUrl> urls = event->mimeData()->urls();
    if (urls.isEmpty()) return;

    for (const QUrl &url : urls) {
        QString filePath = url.toLocalFile();
        QFileInfo fi(filePath);

        if (fi.isDir()) {
            populateFileList(filePath);
        } else if (fi.isFile()) {
            loadAndDisplayFile(filePath);
        }
    }
}

void MainWindow::onOpenFile()
{
    QString filter = L("filter_3d_models") + ";;" + L("supported_formats")
        + " (*.clut *.rgb *.rmap8 *.tmap8 *.tmap32 *.hmap *.pal *.spr *.3d);;" + L("all_files");
    QString filePath = QFileDialog::getOpenFileName(this, L("open_file"), QString(), filter);
    if (!filePath.isEmpty()) {
        loadAndDisplayFile(filePath);
    }
}

void MainWindow::onOpenDirectory()
{
    QString dirPath = QFileDialog::getExistingDirectory(this, L("open_directory"), QString());
    if (!dirPath.isEmpty()) {
        populateFileList(dirPath);
    }
}

void MainWindow::populateFileList(const QString &directory)
{
    m_currentDir = directory;
    m_modelMode = false;
    m_modelSelectedIndex = -1;
    if (m_fileListLabel) m_fileListLabel->setText(L("file_list"));
    m_fileList->clear();

    QDir dir(directory);
    QStringList filters;
    filters << "*.clut" << "*.rgb" << "*.rmap8" << "*.tmap8" << "*.tmap32" << "*.hmap" << "*.pal" << "*.spr"
            << "*.CLUT" << "*.RGB" << "*.RMAP8" << "*.TMAP8" << "*.TMAP32" << "*.HMAP" << "*.PAL" << "*.SPR";

    QFileInfoList fileList = dir.entryInfoList(filters, QDir::Files | QDir::NoSymLinks, QDir::Name);

    int okCount = 0, noPalCount = 0, failCount = 0;
    for (const QFileInfo &fi : fileList) {
        QListWidgetItem *item = new QListWidgetItem(fi.fileName());
        item->setData(Qt::UserRole, fi.absoluteFilePath());

        // Pre-parse so the list immediately shows load status and whether the
        // texture's required palette (CLUT/PAL) dependency was resolved.
        bool ok = m_parser.parseFile(fi.absoluteFilePath());
        const TextureInfo &info = m_parser.getInfo();
        QColor color;
        QString tip = fi.absoluteFilePath() + "\n" +
                      QString::number(fi.size()) + " " + L("unit_bytes") + "\n" + info.formatName;
        if (!ok) {
            color = QColor(235, 90, 90);    // red - failed to load
            tip += "\n" + L("status_failed");
            ++failCount;
        } else {
            bool needsPal = (info.format == TextureFormat::RMAP8 ||
                             info.format == TextureFormat::TMAP8 ||
                             info.format == TextureFormat::SPR);
            bool hasPal = info.usesClut || info.palCount > 0;
            if (needsPal && !hasPal) {
                color = QColor(240, 180, 70); // orange - loaded, no palette
                tip += "\n" + L("status_no_palette");
                ++noPalCount;
            } else {
                color = QColor(110, 210, 130); // green - ok
                tip += "\n" + L("status_loaded");
                ++okCount;
            }
        }
        item->setToolTip(tip);
        item->setForeground(color);

        m_fileList->addItem(item);
    }

    statusBar()->showMessage(L("file_list_summary")
        .arg(fileList.size()).arg(okCount).arg(noPalCount).arg(failCount) + "   | " + L("status_legend"));

    // Auto-select first file
    if (m_fileList->count() > 0) {
        m_fileList->setCurrentRow(0);
        onFileItemClicked(m_fileList->item(0));
    } else {
        showHint(L("drag_hint"));
    }
}

void MainWindow::onFileItemClicked(QListWidgetItem *item)
{
    if (!item) return;
    if (m_modelMode) {
        onModelItemClicked(item->data(Qt::UserRole).toInt());
        return;
    }
    QString filePath = item->data(Qt::UserRole).toString();
    loadAndDisplayFile(filePath);
}

void MainWindow::populateModelList(const QString &path)
{
    m_modelMode = true;
    m_modelPath = path;
    m_modelSelectedIndex = -1;
    if (m_fileListLabel) m_fileListLabel->setText(L("models_list"));
    m_fileList->clear();

    if (!m_model.parse(path)) {
        const QString msg = L("cannot_parse") + ": " + QFileInfo(path).fileName();
        statusBar()->showMessage(msg);
        showHint(msg);
        return;
    }

    QMap<QString, int> seen;
    for (int i = 0; i < m_model.objects.size(); ++i) {
        const ModelObject &o = m_model.objects[i];
        QString name = o.name.isEmpty() ? (L("unnamed_model") + " " + QString::number(i)) : o.name;
        int n = ++seen[name];
        QString display = name;
        if (n > 1) display = name + " #" + QString::number(n);
        QString sub = QString("  · %1:%2  %3:%4  %5:%6")
            .arg(L("parts_label")).arg(o.parts.size())
            .arg(L("polygons_label")).arg(o.totalPolygons)
            .arg(L("vertices_label")).arg(o.totalVertices);
        QListWidgetItem *item = new QListWidgetItem(display + sub);
        item->setData(Qt::UserRole, i);
        item->setForeground(QColor(150, 200, 255));
        m_fileList->addItem(item);
    }

    QString loadMsg = QString("%1: %2 %3")
        .arg(QFileInfo(path).fileName()).arg(m_model.objects.size()).arg(L("models_label"));

    // 3D 世界直接嵌入预览区渲染 (不再是独立窗口)
    const QString baseDir = QFileInfo(path).absolutePath();
    if (m_worldView) {
        m_worldLayout->removeWidget(m_worldView);
        delete m_worldView;
        m_worldView = nullptr;
    }
    m_worldView = new WorldView(m_model, baseDir, m_worldPage);
    m_worldLayout->addWidget(m_worldView, 1);
    m_worldView->setWireframe(m_worldWireBtn->isChecked());
    m_worldView->setSelectedOnly(m_worldSelBtn->isChecked());
    // 贴图直接取自 .3D 同目录: 命中数常驻状态栏右侧 (避免被点击消息覆盖)
    m_texLoaded = m_worldView->loadedTextureCount();
    m_texTotal  = m_worldView->textureSlotCount();
    if (!m_texStatLabel) {
        m_texStatLabel = new QLabel(this);
        m_texStatLabel->setContentsMargins(0, 0, 10, 0);
        statusBar()->addPermanentWidget(m_texStatLabel);
    }
    updateTexStatLabel();
    statusBar()->showMessage(loadMsg);
    showWorld();

    if (m_fileList->count() > 0) {
        m_fileList->setCurrentRow(0);
        onModelItemClicked(0);
    }
}

void MainWindow::onModelItemClicked(int objectIndex)
{
    if (objectIndex < 0 || objectIndex >= m_model.objects.size()) return;
    m_modelSelectedIndex = objectIndex;
    const ModelObject &obj = m_model.objects[objectIndex];
    const QString baseDir = QFileInfo(m_modelPath).absolutePath();

    // 预览区直接聚焦到选中的模型 (在嵌入的 3D 世界中)
    if (m_worldView) {
        m_worldView->setFocusModel(objectIndex);
        m_worldView->setSelectedOnly(m_worldSelBtn->isChecked());
    }
    showWorld();

    updateModelInfoPanel(obj, baseDir);

    statusBar()->showMessage(QString("%1  ·  %2: %3  %4: %5  %6: %7")
        .arg(obj.name.isEmpty() ? L("unnamed_model") : obj.name)
        .arg(L("parts_label")).arg(obj.parts.size())
        .arg(L("polygons_label")).arg(obj.totalPolygons)
        .arg(L("vertices_label")).arg(obj.totalVertices));
}

void MainWindow::onWorldReset()
{
    if (m_worldView) m_worldView->resetView();
}

void MainWindow::onWorldWireToggled(bool on)
{
    if (m_worldView) m_worldView->setWireframe(on);
}

void MainWindow::onWorldSelToggled(bool on)
{
    if (m_worldView) m_worldView->setSelectedOnly(on);
}

void MainWindow::updateModelInfoPanel(const ModelObject &obj, const QString &baseDir)
{
    // 配色随主题变化 (浅色主题下保证可读性)
    const QString cHead   = m_isDarkTheme ? "#5b9bff" : "#2f6fed";
    const QString cKey    = m_isDarkTheme ? "#8a93a6" : "#6b7280";
    const QString cVal    = m_isDarkTheme ? "#d8dce6" : "#2f3746";
    const QString cBody   = m_isDarkTheme ? "#c9d1e0" : "#374151";
    const QString cBorder = m_isDarkTheme ? "rgba(120,130,150,0.35)" : "rgba(120,130,150,0.45)";
    auto head = [&](const QString &t) {
        return QString("<div style='font-weight:600;font-size:12px;color:") + cHead
            + ";margin:12px 0 5px;padding-bottom:4px;border-bottom:1px solid " + cBorder + ";'>"
            + t + "</div>";
    };
    auto row = [&](const QString &k, const QString &v) {
        return QString("<tr><td width='118' align='right' valign='top' "
                       "style='padding:3px 12px 3px 0;color:") + cKey
            + ";white-space:nowrap;'>" + k
            + "</td><td style='padding:3px 0;color:" + cVal + ";'>" + v + "</td></tr>";
    };

    QString html;
    html += head(L("model_info"));
    html += "<table style='width:100%;border-collapse:collapse;font-size:12px;'>";
    html += row(L("model_name"), obj.name.isEmpty() ? L("unnamed_model") : obj.name);
    if (obj.objectId >= 0) html += row(L("object_id_label"), QString::number(obj.objectId));
    html += row(L("parts_label"), QString::number(obj.parts.size()));
    html += row(L("polygons_label"), QString::number(obj.totalPolygons));
    html += row(L("vertices_label"), QString::number(obj.totalVertices));
    if (obj.hasBounds) {
        html += row(L("bounding_box_label"),
            QString("X[%1..%2]<br>Y[%3..%4]<br>Z[%5..%6]")
                .arg(obj.minX).arg(obj.maxX).arg(obj.minY).arg(obj.maxY).arg(obj.minZ).arg(obj.maxZ));
    }
    html += "</table>";

    // Polygon groups
    html += head(L("poly_type_label"));
    for (const ModelPart &p : obj.parts) {
        QString t = p.polyType;
        if (p.textureIndex >= 0) t += "  [T" + QString::number(p.textureIndex) + "]";
        if (!p.name.isEmpty()) t += "  (" + p.name + ")";
        html += "<div style='font-size:12px;color:" + cBody + ";padding:3px 0;'>" + t + "</div>";
    }

    // Textures (loaded together with the model)
    html += head(L("model_textures_label"));
    QVector<int> texIdx = obj.textureIndices();
    if (texIdx.isEmpty()) {
        html += "<div style='font-size:12px;color:" + cBody + ";padding:3px 0;'>" + L("no_model_textures") + "</div>";
    } else {
        for (int idx : texIdx) {
            auto it = m_model.textures.find(idx);
            if (it == m_model.textures.end()) continue;
            const ModelTextureRef &r = *it;
            // 贴图按 .3D 所在目录解析 (与渲染使用的是同一套路径)
            const QString diffPath = resolveModelTexturePath(baseDir, r.fileName);
            const bool exists = !diffPath.isEmpty();
            QString status = exists ? L("status_present") : L("status_absent");
            QString color = exists ? "#6fd28a" : "#f0b44a";
            QString line = "T" + QString::number(idx) + ": <b>" + r.fileName + "</b>"
                + "  [" + r.format + " " + QString::number(r.width) + "x" + QString::number(r.height) + "]";
            if (!r.clutFile.isEmpty())
                line += "  Clut:" + (r.clutMode.isEmpty() ? QString() : r.clutMode + " ") + r.clutFile;
            if (r.animated) line += "  (" + L("animated_label") + " " + QString::number(r.animFrames) + ")";
            line += "  - <span style='color:" + color + ";'>" + status + "</span>";
            html += "<div style='font-size:12px;color:" + cBody + ";padding:3px 0;'>" + line + "</div>";
            if (!r.reflectanceFile.isEmpty()) {
                const bool reflOk = !resolveModelTexturePath(baseDir, r.reflectanceFile).isEmpty();
                const QString rc = reflOk ? "#8fb7e0" : "#f0b44a";
                html += "<div style='font-size:12px;color:" + cBody + ";padding:0 0 3px 14px;'>"
                    + L("reflectance_label") + ": " + r.reflectanceFile
                    + "  - <span style='color:" + rc + ";'>"
                    + (reflOk ? L("status_present") : L("status_absent")) + "</span></div>";
            }
        }
    }

    m_infoPanel->setHtml(html);
}

void MainWindow::onFileItemDoubleClicked(QListWidgetItem *item)
{
    Q_UNUSED(item);
}

void MainWindow::loadAndDisplayFile(const QString &filePath)
{
    // Stop any playing animation
    if (m_isPlaying) {
        onPlayPause();
    }

    if (m_texStatLabel) { m_texLoaded = 0; m_texTotal = 0; updateTexStatLabel(); }

    // A .3D model file is handled by the model browser (list of models).
    if (QFileInfo(filePath).suffix().toLower() == "3d") {
        populateModelList(filePath);
        return;
    }

    // Non-model file: leave model mode.
    m_modelMode = false;
    m_modelSelectedIndex = -1;
    if (m_fileListLabel) m_fileListLabel->setText(L("file_list"));

    if (!m_parser.parseFile(filePath)) {
        showHint(L("cannot_parse") + ": " + QFileInfo(filePath).fileName());
        m_scrollArea->setOriginalImage(QImage());
        m_infoPanel->clear();
        updateAnimationControls();
        return;
    }

    // SPR auto-loads its .PAL inside the parser; only warn (no blocking dialog)
    // if no palette could be located in the same directory.
    if (m_parser.getInfo().format == TextureFormat::SPR && m_parser.getPalPalettes().isEmpty()) {
        statusBar()->showMessage(L("spr_no_pal_warning"));
    }

    m_currentFrame = 0;
    QImage img = m_parser.getImage(0);
    updateImageDisplay(img);
    updateInfoPanel(m_parser.getInfo());
    updateAnimationControls();

    // Auto-fit
    if (img.isNull()) {
        showHint(L("no_image_data"));
    } else {
        showImage();
        m_scrollArea->fitToImage(img);
        m_zoomLevel = m_scrollArea->zoomLevel();
    }

    statusBar()->showMessage(L("msg_loaded")
        .arg(m_parser.getInfo().fileName)
        .arg(m_parser.getInfo().width)
        .arg(m_parser.getInfo().height));
}

void MainWindow::updateImageDisplay(const QImage &image)
{
    if (image.isNull()) {
        m_imageLabel->setPixmap(QPixmap());
        return;
    }

    m_imageLabel->setPixmap(QPixmap::fromImage(image));
    m_imageLabel->adjustSize();
}

void MainWindow::updateInfoPanel(const TextureInfo &info)
{
    // 信息面板配色随主题变化 (避免浅色主题下白底浅字不可读)
    const QString cHead   = m_isDarkTheme ? "#5b9bff" : "#2f6fed";
    const QString cKey    = m_isDarkTheme ? "#8a93a6" : "#6b7280";
    const QString cVal    = m_isDarkTheme ? "#d8dce6" : "#2f3746";
    const QString cBorder = m_isDarkTheme ? "rgba(120,130,150,0.35)" : "rgba(120,130,150,0.45)";
    auto head = [&](const QString &t) {
        return QString("<div style='font-weight:600;font-size:12px;color:") + cHead
            + ";margin:12px 0 5px;padding-bottom:4px;border-bottom:1px solid " + cBorder + ";'>"
            + t + "</div>";
    };
    // 固定标签列宽并右对齐，保证所有取值从同一竖线起排 -> 文字精确对齐
    auto row = [&](const QString &k, const QString &v) {
        return QString("<tr><td width='118' align='right' valign='top' "
                       "style='padding:3px 12px 3px 0;color:") + cKey
            + ";white-space:nowrap;'>" + k
            + "</td><td style='padding:3px 0;color:" + cVal + ";'>" + v + "</td></tr>";
    };

    QString html;
    html += head(L("basic_info"));
    html += "<table style='width:100%;border-collapse:collapse;font-size:12px;'>";
    html += row(L("file_name"), info.fileName);
    // 格式名 (技术标识符) + 按当前语言给出的说明
    {
        const QString fmtKey  = "fmt_" + info.formatName;
        const QString fmtDesc = L(fmtKey);
        html += row(L("format"), fmtDesc == fmtKey
            ? info.formatName
            : info.formatName + "  (" + fmtDesc + ")");
    }
    html += row(L("dimensions"), QString("%1 × %2").arg(info.width).arg(info.height));
    html += row(L("color_depth"), QString::number(info.colorDepth) + " " + L("unit_bit"));
    html += row(L("file_size"), QString::number(info.fileSize) + " " + L("unit_bytes"));
    html += row(L("header_size"), QString::number(info.headerSize) + " " + L("unit_bytes"));
    html += row(L("alpha_channel"), info.hasAlpha ? L("yes") : L("no"));
    html += "</table>";

    if (info.isAnimated) {
        html += head(L("animation_info"));
        html += "<table style='width:100%;border-collapse:collapse;font-size:12px;'>";
        html += row(L("frame_count"), QString::number(info.frameCount));
        html += row(L("frame_height"), QString::number(info.frameHeight));
        html += "</table>";
    }

    if (info.usesClut || info.palCount > 0) {
        html += head(L("palette_info"));
        html += "<table style='width:100%;border-collapse:collapse;font-size:12px;'>";
        if (info.usesClut)
            html += row(L("palette_file"), QFileInfo(info.clutFile).fileName());
        if (info.palCount > 0)
            html += row(L("pal_count"), QString::number(info.palCount));
        html += "</table>";
    }

    if (info.format == TextureFormat::SPR) {
        html += head(L("spr_label"));
        html += "<table style='width:100%;border-collapse:collapse;font-size:12px;'>";
        html += row(L("frame_count"), QString::number(info.frameCount));
        html += row(L("pal_status"), m_parser.getPalPalettes().isEmpty() ? L("not_loaded") : L("loaded"));
        if (!m_parser.getPalPalettes().isEmpty())
            html += row(L("palettes"), QString::number(m_parser.getPalPalettes().size()));
        html += "</table>";
    }

    html += head(L("statistics"));
    html += "<table style='width:100%;border-collapse:collapse;font-size:12px;'>";
    html += row(L("total_pixels"),
                QString::number(static_cast<qulonglong>(info.width) * info.height));
    if (info.fileSize > 0) {
        double bpp = (double)info.fileSize * 8.0 / (info.width * info.height);
        html += row(L("actual_bpp"), QString::number(bpp, 'f', 2) + " bpp");
    }
    html += "</table>";

    m_infoPanel->setHtml(html);
}

void MainWindow::updateAnimationControls()
{
    const TextureInfo &info = m_parser.getInfo();
    bool hasAnimation = info.isAnimated && info.frameCount > 1;

    m_playPauseBtn->setEnabled(hasAnimation);
    m_stopBtn->setEnabled(hasAnimation);
    m_frameSlider->setEnabled(hasAnimation);

    if (hasAnimation) {
        m_frameSlider->setRange(0, info.frameCount - 1);
        m_frameSlider->setValue(0);
        m_frameLabel->setText(QString("%1: %2 / %3").arg(L("frame")).arg(1).arg(info.frameCount));
    } else {
        m_frameSlider->setRange(0, 0);
        m_frameSlider->setValue(0);
        m_frameLabel->setText("0 / 0");
    }
}

void MainWindow::onZoomIn()
{
    m_zoomLevel *= ZOOM_FACTOR;
    m_scrollArea->setZoomLevel(m_zoomLevel);
}

void MainWindow::onZoomOut()
{
    m_zoomLevel /= ZOOM_FACTOR;
    m_scrollArea->setZoomLevel(m_zoomLevel);
}

void MainWindow::onFitToWindow()
{
    m_scrollArea->fitToWindow();
    m_zoomLevel = m_scrollArea->zoomLevel();
}

void MainWindow::onExportPng()
{
    QImage img;
    QString defaultName;
    if (m_modelMode) {
        if (!m_worldView) {
            QMessageBox::warning(this, L("export_failed"), L("no_image_to_export"));
            return;
        }
        // 模型模式: 导出当前 3D 世界的渲染帧
        img = m_worldView->grabFrame();
        defaultName = QFileInfo(m_modelPath).completeBaseName() + ".png";
    } else {
        img = m_parser.getImage(m_currentFrame);
        if (img.isNull()) {
            QMessageBox::warning(this, L("export_failed"), L("no_image_to_export"));
            return;
        }
        defaultName = QFileInfo(m_parser.getInfo().fileName).completeBaseName() + ".png";
    }

    QString filePath = QFileDialog::getSaveFileName(this, L("export_png"), defaultName, L("filter_png"));
    if (!filePath.isEmpty()) {
        if (img.save(filePath, "PNG")) {
            statusBar()->showMessage(L("msg_exported").arg(filePath));
        } else {
            QMessageBox::warning(this, L("export_failed"), L("msg_cannot_save").arg(filePath));
        }
    }
}

void MainWindow::onPlayPause()
{
    if (m_isPlaying) {
        m_animTimer->stop();
        m_isPlaying = false;
        m_playPauseBtn->setText(L("play"));
    } else {
        if (m_parser.getFrameCount() <= 1) return;
        m_isPlaying = true;
        m_playPauseBtn->setText(L("pause"));
        m_animTimer->start();
    }
}

void MainWindow::onStop()
{
    m_animTimer->stop();
    m_isPlaying = false;
    m_playPauseBtn->setText(L("play"));
    m_currentFrame = 0;
    m_frameSlider->setValue(0);

    QImage img = m_parser.getImage(0);
    updateImageDisplay(img);
    m_scrollArea->setOriginalImage(img);
    m_frameLabel->setText(QString("%1: %2 / %3").arg(L("frame")).arg(1).arg(m_parser.getFrameCount()));
}

void MainWindow::onFrameChanged(int value)
{
    m_currentFrame = value;
    QImage img = m_parser.getFrame(value);
    if (!img.isNull()) {
        updateImageDisplay(img);
        m_scrollArea->setOriginalImage(img);
    }
    m_frameLabel->setText(QString("%1: %2 / %3").arg(L("frame")).arg(value + 1).arg(m_parser.getFrameCount()));
}

void MainWindow::onAnimationTick()
{
    int totalFrames = m_parser.getFrameCount();
    if (totalFrames <= 1) return;

    m_currentFrame = (m_currentFrame + 1) % totalFrames;
    m_frameSlider->blockSignals(true);
    m_frameSlider->setValue(m_currentFrame);
    m_frameSlider->blockSignals(false);

    QImage img = m_parser.getFrame(m_currentFrame);
    if (!img.isNull()) {
        updateImageDisplay(img);
        m_scrollArea->setOriginalImage(img);
    }
    m_frameLabel->setText(QString("%1: %2 / %3").arg(L("frame")).arg(m_currentFrame + 1).arg(totalFrames));
}

void MainWindow::onThemeDark()
{
    applyTheme(true);
}

void MainWindow::onThemeLight()
{
    applyTheme(false);
}

void MainWindow::onLanguageEnglish()
{
    Localization::instance().loadLanguage("en");
    m_langEnAct->setChecked(true);
    m_langZhAct->setChecked(false);
    retranslateUI();
}

void MainWindow::onLanguageChinese()
{
    Localization::instance().loadLanguage("zh");
    m_langEnAct->setChecked(false);
    m_langZhAct->setChecked(true);
    retranslateUI();
}

void MainWindow::onAbout()
{
    QString aboutText = QString(
        "<h2>BeachLattice</h2>"
        "<p><b>%1:</b> %2</p>"
        "<p><b>%3:</b> %4</p>"
        "<p><b>%5:</b> CLUT, RGB, RMAP8, TMAP8, TMAP32, HMAP</p>"
        "<p>%6</p>"
    ).arg(L("version")).arg(APP_VERSION)
     .arg(L("author")).arg(L("author_name"))
     .arg(L("supported_formats"))
     .arg(L("drag_files_to_view"));

    QMessageBox::about(this, L("about"), aboutText);
}

void MainWindow::updateTexStatLabel()
{
    if (!m_texStatLabel)
        return;
    if (m_texTotal <= 0) {
        m_texStatLabel->clear();
        return;
    }
    m_texStatLabel->setText(QString("%1 %2/%3")
                                .arg(L("model_textures_label"))
                                .arg(m_texLoaded).arg(m_texTotal));
}

void MainWindow::retranslateUI()
{
    setWindowTitle(L("app_title"));

    // 菜单标题 (此前只取首字 -> 实际显示为"文/视/帮", 现改为完整词条)
    m_fileMenu->setTitle(L("menu_file"));
    m_viewMenu->setTitle(L("menu_view"));
    m_helpMenu->setTitle(L("menu_help"));
    m_themeMenu->setTitle(L("theme"));
    m_langMenu->setTitle(L("language"));

    m_exitAct->setText(L("exit"));
    m_openFileAct->setText(L("open_file"));
    m_openDirAct->setText(L("open_directory"));
    m_zoomInAct->setText(L("zoom_in"));
    m_zoomOutAct->setText(L("zoom_out"));
    m_fitWindowAct->setText(L("fit_window"));
    m_exportPngAct->setText(L("export_png"));
    m_themeDarkAct->setText(L("theme_dark"));
    m_themeLightAct->setText(L("theme_light"));
    m_aboutAct->setText(L("about"));

    // 3D 世界控制条
    m_worldResetBtn->setText(L("world_reset"));
    m_worldWireBtn->setText(L("world_wireframe"));
    m_worldSelBtn->setText(L("world_selected_only"));

    if (!m_isPlaying) {
        m_playPauseBtn->setText(L("play"));
    } else {
        m_playPauseBtn->setText(L("pause"));
    }
    m_stopBtn->setText(L("stop"));

    if (m_fileListLabel)
        m_fileListLabel->setText(m_modelMode ? L("models_list") : L("file_list"));

    updateTexStatLabel();

    // 空态提示
    if (m_previewStack && m_previewStack->currentIndex() == PAGE_HINT
        && m_parser.getInfo().fileName.isEmpty() && !m_modelMode) {
        m_hintLabel->setText(L("drag_hint"));
    }

    // Refresh info panel
    if (m_modelMode && m_modelSelectedIndex >= 0 && m_modelSelectedIndex < m_model.objects.size()) {
        updateModelInfoPanel(m_model.objects[m_modelSelectedIndex], QFileInfo(m_modelPath).absolutePath());
    } else if (!m_parser.getInfo().fileName.isEmpty()) {
        updateInfoPanel(m_parser.getInfo());
    }
}

#include "mainwindow.moc"
