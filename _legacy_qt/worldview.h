#pragma once

#include <QWidget>
#include <QImage>
#include <QMap>
#include <QVector3D>
#include "modelparser.h"
#include "texparser.h"

// Self-contained software 3D renderer (perspective-correct textured triangles,
// no OpenGL dependency). Renders the parsed .3D world in world coordinates.
//
// 注意: 该视图直接嵌入主窗口的预览区使用 (不再有独立的 3D 世界窗口)。
class WorldView : public QWidget {
    Q_OBJECT
public:
    explicit WorldView(const Model3D &model, const QString &baseDir, QWidget *parent = nullptr);

    void setFocusModel(int index);   // -1 = show all models
    void setSelectedOnly(bool on);
    void setWireframe(bool on);
    void resetView();

    // 渲染一帧并返回, 用于导出 PNG
    QImage grabFrame();

    // 与 .3D 同目录的贴图加载统计 (已加载槽位数 / 纹理表槽位总数)
    int loadedTextureCount() const;
    int textureSlotCount() const { return m_model.textures.size(); }

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void buildTextures();
    void computeBounds();
    void render();

    const Model3D &m_model;
    QString m_baseDir;
    QMap<int, QImage> m_textures;     // texture index -> RGB32 image (or null)

    double m_azim = 0.6, m_elev = 0.35, m_dist = 1000.0;
    QVector3D m_center{0, 0, 0};
    double m_radius = 1000.0;

    bool m_wireframe = false;
    int  m_focus = -1;          // focused model object index, -1 = all
    bool m_selectedOnly = false;

    bool  m_dragging = false;
    QPoint m_lastMouse;

    QImage m_frame;
};
