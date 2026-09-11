#include <QApplication>
#include <QFontDatabase>
#include <QDebug>
#include "mainwindow.h"

// 加载内嵌的方正楷体简体, 返回字体家族名 (失败返回空串, 调用方回退默认字体)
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

    // 全局界面字体: 方正楷体简体
    const QString family = loadAppFont();
    if (!family.isEmpty()) {
        QFont font(family, 11);
        app.setFont(font);
    }

    MainWindow window;
    window.show();

    if (argc > 1) {
        QString filePath = QString::fromLocal8Bit(argv[1]);
        window.loadAndDisplayFile(filePath);
    }

    return app.exec();
}
