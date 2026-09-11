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
#include "texparser.h"
#include "modelparser.h"
#include "localization.h"

class ZoomScrollArea;
class WorldView;
class QVBoxLayout;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

    void loadAndDisplayFile(const QString &filePath);

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private slots:
    void onOpenFile();
    void onOpenDirectory();
    void onFileItemClicked(QListWidgetItem *item);
    void onFileItemDoubleClicked(QListWidgetItem *item);
    void onZoomIn();
    void onZoomOut();
    void onFitToWindow();
    void onExportPng();
    void onPlayPause();
    void onStop();
    void onFrameChanged(int value);
    void onAnimationTick();
    void onThemeDark();
    void onThemeLight();
    void onLanguageEnglish();
    void onLanguageChinese();
    void onAbout();
    void onWorldReset();
    void onWorldWireToggled(bool on);
    void onWorldSelToggled(bool on);

private:
    void setupUI();
    void setupToolBar();
    void setupMenuBar();
    void setupConnections();
    void applyTheme(bool dark);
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

    QToolBar *m_toolBar;
    QListWidget *m_fileList;
    ZoomScrollArea *m_scrollArea;
    QLabel *m_imageLabel;
    QLabel *m_hintLabel;
    QTextEdit *m_infoPanel;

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
    QAction *m_themeDarkAct;
    QAction *m_themeLightAct;
    QAction *m_langEnAct;
    QAction *m_langZhAct;
    QAction *m_aboutAct;
    QAction *m_exitAct;

    QMenu *m_fileMenu;
    QMenu *m_viewMenu;
    QMenu *m_helpMenu;
    QMenu *m_themeMenu;
    QMenu *m_langMenu;

    TexParser m_parser;
    QString m_currentDir;
    int m_currentFrame;
    double m_zoomLevel;
    bool m_isPlaying;
    bool m_isDarkTheme;
    static constexpr double ZOOM_FACTOR = 1.25;
    static constexpr int ANIM_INTERVAL_MS = 100;
    static constexpr const char* APP_VERSION = "1.0.3";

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
protected:
    void wheelEvent(QWheelEvent *event) override;
private:
    void applyZoom();
    double m_zoomLevel;
    QImage m_originalImage;
    QLabel *m_imageLabel;
};

#endif // MAINWINDOW_H
