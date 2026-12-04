#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QListWidget>
#include <QLabel>
#include <QScrollArea>
#include <QSlider>
#include <QTimer>
#include <QToolBar>
#include <QStatusBar>
#include <QSplitter>
#include <QGroupBox>
#include <QTextEdit>
#include <QPushButton>
#include <QAction>
#include <QMenu>
#include <QStackedWidget>
#include <QVector>
#include "texparser.h"
#include "modelparser.h"
#include "localization.h"

class ZoomScrollArea;
class WorldView;
class ClassicTitleBar;
class TextureThumb;
class EdgeHandle;
class QVBoxLayout;
class QMenuBar;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

    void loadAndDisplayFile(const QString &filePath);
    void createEdgeHandles();
    void layoutEdgeHandles();

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;

private slots:
    void onOpenFile();
    void onOpenDirectory();
    void onFileItemClicked(QListWidgetItem *item);
    void onFileItemDoubleClicked(QListWidgetItem *item);
    void onZoomIn();
    void onZoomOut();
    void onFitToWindow();
    void onExportPng();
    void onExportModel();
    void onPlayPause();
    void onStop();
    void onFrameChanged(int value);
    void onAnimationTick();
    void onLanguageEnglish();
    void onLanguageChinese();
    void onAbout();
    void onWorldReset();
    void onWorldWireToggled(bool on);
    void onWorldSelToggled(bool on);
    void onLogClear();

private:
    void setupUI();
    void setupToolBar();
    void setupMenuBar();
    void setupConnections();
    void applyClassicTheme();

    QWidget *createPanelHeader(const QString &title, QWidget *parent,
                               QLabel **titleOut, QWidget *extra = nullptr);
    QWidget *createAssetPanel(QWidget *parent);
    QWidget *createStagePanel(QWidget *parent);
    QWidget *createInspectorPanel(QWidget *parent);
    QWidget *createLogBar(QWidget *parent);

    void appendLog(const QString &text, const QString &kind = QString());

    void updateImageDisplay(const QImage &image);
    void updateInfoPanel(const TextureInfo &info);
    void updateAnimationControls();
    void populateFileList(const QString &directory);
    void retranslateUI();
    void updateTexStatLabel();

    // 预览区三态切换: 空提示 / 图像 / 3D 世界
    void showHint(const QString &text);
    void showImage();
    void showWorld();

    // 3D model mode
    void populateModelList(const QString &path);
    void onModelItemClicked(int objectIndex);
    void updateModelInfoPanel(const ModelObject &obj, const QString &baseDir);

    // 窗口外框 (无边框自绘标题栏)
    void updateTitleBarDocument();

    ClassicTitleBar *m_titleBar = nullptr;
    QMenuBar *m_menuBar = nullptr;
    QToolBar *m_toolBar;
    QVector<EdgeHandle*> m_edgeHandles;
    QListWidget *m_fileList;
    ZoomScrollArea *m_scrollArea;
    QLabel *m_imageLabel;
    QLabel *m_hintLabel;
    QTextEdit *m_infoPanel;

    // 日志终端
    QTextEdit *m_logView = nullptr;
    QLabel *m_logCount = nullptr;
    int m_logLines = 0;

    // 面板标题 (随语言切换更新)
    QLabel *m_assetsTitle = nullptr;
    QLabel *m_assetsCount = nullptr;
    QLabel *m_stageTitle = nullptr;
    QLabel *m_inspTitle = nullptr;
    QLabel *m_inspCaption = nullptr;
    QLabel *m_texStripTitle = nullptr;
    QLabel *m_logTitle = nullptr;

    // 工具栏右侧指示
    QLabel *m_hudTex = nullptr;
    QLabel *m_hudZoom = nullptr;

    // 2D 贴图检视条
    TextureThumb *m_thumb = nullptr;
    QLabel *m_thumbTarget = nullptr;
    QLabel *m_thumbSize = nullptr;
    QLabel *m_thumbFmt = nullptr;
    QLabel *m_thumbPick = nullptr;
    QLabel *m_zoomBadge = nullptr;
    QList<QLabel*> m_metaKeys;

    // 预览区 (图像 / 3D 世界 共用同一区域)
    QStackedWidget *m_previewStack;
    QWidget *m_worldPage = nullptr;
    QVBoxLayout *m_worldLayout = nullptr;
    WorldView *m_worldView = nullptr;
    QPushButton *m_worldResetBtn = nullptr;
    QPushButton *m_worldWireBtn = nullptr;
    QPushButton *m_worldSelBtn = nullptr;
    static constexpr int PAGE_HINT = 0;
    static constexpr int PAGE_IMAGE = 1;
    static constexpr int PAGE_WORLD = 2;

    QWidget *m_animWidget;
    QSlider *m_frameSlider;
    QLabel *m_frameLabel;
    QPushButton *m_playPauseBtn;
    QPushButton *m_stopBtn;
    QTimer *m_animTimer;

    QAction *m_openFileAct;
    QAction *m_openDirAct;
    QAction *m_zoomInAct;
    QAction *m_zoomOutAct;
    QAction *m_fitWindowAct;
    QAction *m_exportPngAct;
    QAction *m_exportModelAct;
    QAction *m_wireAct;
    QAction *m_selOnlyAct;
    QAction *m_langEnAct;
    QAction *m_langZhAct;
    QAction *m_aboutAct;
    QAction *m_exitAct;

    QMenu *m_fileMenu;
    QMenu *m_viewMenu;
    QMenu *m_toolMenu;
    QMenu *m_helpMenu;
    QMenu *m_langMenu;

    TexParser m_parser;
    QString m_currentDir;
    int m_currentFrame;
    double m_zoomLevel;
    bool m_isPlaying;
    static constexpr double ZOOM_FACTOR = 1.25;
    static constexpr int ANIM_INTERVAL_MS = 100;
    static constexpr const char* APP_VERSION = "1.0.4";

    // 3D model mode: when a .3D file is loaded the left list shows models
    Model3D m_model;
    bool    m_modelMode = false;
    int     m_modelSelectedIndex = -1;
    QString m_modelPath;
    QLabel *m_fileListLabel = nullptr;

    // 状态栏常驻: 与 .3D 同目录的贴图加载命中数
    QLabel *m_texStatLabel = nullptr;
    int     m_texLoaded = 0;
    int     m_texTotal  = 0;
};

// 缩放预览滚动区 (深色舞台底 + 滚轮缩放)
class ZoomScrollArea : public QScrollArea
{
    Q_OBJECT
public:
    explicit ZoomScrollArea(QWidget *parent = nullptr);
    void setOriginalImage(const QImage &image);
    void setZoomLevel(double level);
    double zoomLevel() const { return m_zoomLevel; }
    void fitToImage(const QImage &image);
    void fitToWindow();
    const QImage& originalImage() const { return m_originalImage; }
signals:
    void zoomChanged(double level);
protected:
    void wheelEvent(QWheelEvent *event) override;
private:
    void applyZoom();
    double m_zoomLevel;
    QImage m_originalImage;
    QLabel *m_imageLabel;
};

// 无边框窗口自绘标题栏 (Windows 95/2000 经典深蓝渐变)
class ClassicTitleBar : public QWidget
{
    Q_OBJECT
public:
    explicit ClassicTitleBar(QWidget *parent = nullptr);
    void setDocument(const QString &doc);
    QSize sizeHint() const override { return QSize(600, 26); }
protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;
private:
    QRect buttonRect(int index) const;
    int   buttonAt(const QPoint &pos) const;
    QString m_doc;
    QPoint  m_pressGlobal;
    QPoint  m_pressWindow;
    bool    m_dragging = false;
    int     m_hover = -1;
};

// 无边框窗口的边缘缩放手柄 (5px 透明条, 覆盖在窗口最外圈)
class EdgeHandle : public QWidget
{
public:
    EdgeHandle(Qt::Edges edges, QWidget *parent);
protected:
    void mousePressEvent(QMouseEvent *event) override;
private:
    Qt::Edges m_edges;
};

// 棋盘底贴图缩略图 (最近邻缩放)
class TextureThumb : public QWidget
{
    Q_OBJECT
public:
    explicit TextureThumb(QWidget *parent = nullptr);
    void setImage(const QImage &image);
    void setScale(double scale);
    double scale() const { return m_scale; }
    QSize sizeHint() const override { return QSize(128, 128); }
protected:
    void paintEvent(QPaintEvent *event) override;
private:
    QImage m_image;
    double m_scale = 1.0;
};

#endif // MAINWINDOW_H
