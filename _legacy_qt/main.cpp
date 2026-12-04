#include <QApplication>
#include <QFontDatabase>
#include <QFont>
#include <QDebug>
#include "mainwindow.h"

// 加载内嵌的方正楷体简体, 返回字体家族名 (失败返回空串, 调用方回退默认字体)
// 界面已改为 Windows 95/2000 经典宋体观感, 该字体仅作可选备用。
static QString loadAppFont()
{
    const int id = QFontDatabase::addApplicationFont(":/fonts/FangZhengKaiTiJianTi-1.ttf");
    if (id < 0) {
        qWarning() << "Failed to load FangZhengKaiTiJianTi-1.ttf";
        return QString();
    }
    const QStringList families = QFontDatabase::applicationFontFamilies(id);
    return families.isEmpty() ? QString() : families.first();
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setApplicationName("BeachLattice");
    app.setOrganizationName("BeachLattice");

    Q_UNUSED(loadAppFont);

    // 全局界面字体: 宋体 9pt。经典 Windows 编辑器密度下, 宋体的中文
    // 等宽结构与 Win9x 的 MS Sans Serif 最接近。
    // 想切回内嵌方正楷体: QFont(loadAppFont(), 9)
    QFont font(QStringLiteral("SimSun"), 9);
    app.setFont(font);

    MainWindow window;
    window.show();

    if (argc > 1) {
        QString filePath = QString::fromLocal8Bit(argv[1]);
        window.loadAndDisplayFile(filePath);
    }

    return app.exec();
}
