#include "mainwindow.h"
#include "runtimeshape.h"
#include "sb_version.h"

#include "soundbridge/logging.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QMessageLogContext>
#include <QSettings>
#include <cstdlib>

namespace {

constexpr const char *kTag = "App.Main";

soundbridge::LogLevel toSdkLevel(QtMsgType type)
{
    switch (type) {
    case QtDebugMsg:
        return soundbridge::LogLevel::Debug;
    case QtInfoMsg:
        return soundbridge::LogLevel::Info;
    case QtWarningMsg:
        return soundbridge::LogLevel::Warning;
    case QtCriticalMsg:
        return soundbridge::LogLevel::Error;
    case QtFatalMsg:
        return soundbridge::LogLevel::Fatal;
    }
    return soundbridge::LogLevel::Info;
}

void qtToSdkMessageHandler(QtMsgType type, const QMessageLogContext &context, const QString &msg)
{
    const QString fileName = context.file ? QString::fromUtf8(context.file) : QString("-");
    const QString functionName
        = context.function ? QString::fromUtf8(context.function) : QString("-");
    const QString finalMessage
        = QString("[%1:%2] [%3] %4").arg(fileName).arg(context.line).arg(functionName).arg(msg);

    soundbridge::LogMessage(toSdkLevel(type), kTag, finalMessage.toUtf8().constData());

    if (type == QtFatalMsg) {
        abort();
    }
}

/* 便携态的状态落点切换（doc/distribution-spec.md §4.2，ADR 0024）。
 *
 * 必须在任何 QSettings 消费点之前执行。放在 QApplication 构造之后的理由是一条
 * 硬事实：Qt 5 的 applicationDirPath() 在 QCoreApplication 实例存在之前会告警并
 * 返回空串，而此时形态判定必然出错（marker 永远找不到 ⇒ 恒为安装态）。MainWindow
 * 之前没有任何 QSettings 使用，因此与「QApplication 之前」语义等价。
 *
 * 安装态零改动：六处无参 QSettings（app/mainwindow.cpp）一行不改，落点仍是
 * HKCU\Software\SoundBridge\SoundBridge。安装态不转 ini 是硬理由：QStringList 在
 * IniFormat 下按逗号分隔存读，而 library/favorites 存绝对路径，Windows 文件名
 * 合法含逗号，一旦出现 ", " 就会被切成两条。 */
void configureRuntimeStorage()
{
    if (!sb_app::isPortableRuntime()) {
        return;
    }
    QSettings::setDefaultFormat(QSettings::IniFormat);
    // IniFormat 的 UserScope 根换到 exe 目录 ⇒ <exe>/SoundBridge/SoundBridge.ini。
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                       QCoreApplication::applicationDirPath());
}

/* 目录可写性探测（只服务日志兜底，不用于形态判定）：
   mkpath 成功不代表可写（只读盘上目录可能存在），所以落一个探针文件再删掉。 */
bool ensureWritableDirectory(const QString &path)
{
    if (!QDir().mkpath(path)) {
        return false;
    }
    QFile probe(path + QString("/.write_probe_%1").arg(QCoreApplication::applicationPid()));
    if (!probe.open(QIODevice::WriteOnly)) {
        return false;
    }
    probe.close();
    probe.remove();
    return true;
}

/* 日志根：两形态都优先 `<exe>/log`，不可写才兜底 `%LOCALAPPDATA%\SoundBridge\log`
   （§4.3）。这条不对称是刻意的——日志是诊断产物、跟二进制走；状态必须活过卸载。 */
QString resolveLogDirectory()
{
    const QString besideExe = QCoreApplication::applicationDirPath() + "/log";
    if (ensureWritableDirectory(besideExe)) {
        return besideExe;
    }
    const QString localAppData = qEnvironmentVariable("LOCALAPPDATA");
    if (!localAppData.isEmpty()) {
        const QString fallback = localAppData + "/SoundBridge/log";
        if (ensureWritableDirectory(fallback)) {
            return fallback;
        }
    }
    return besideExe;
}

void initSdkLogSystem()
{
    const QString logDir = resolveLogDirectory();

    soundbridge::LogConfig config;
    config.directory           = logDir.toStdString();
    config.filePrefix          = "soundbridge";
    config.singleFileSizeBytes = 10 * 1024 * 1024;
    config.maxFileCount        = 20;
    soundbridge::InitializeLogging(config);

    qInstallMessageHandler(qtToSdkMessageHandler);

    // 版本的用户可见面只有两处：exe 属性页与这行日志（doc/distribution-spec.md §2.4）。
    // 带运行期 qVersion() 是刻意的：本图头号已证故障是「包里缺 / 装错 Qt DLL」，
    // 编译期版本与运行期不一致是这类问题唯一能从日志直读的信号。
    soundbridge::LogPrintf(soundbridge::LogLevel::Info, kTag,
                           "SoundBridge %s starting (Qt %s runtime, %s build)", SB_VERSION,
                           qVersion(), SB_BUILD_TYPE);
}

void initCJKFont()
{
    // 方案 B：运行时检测系统 CJK 字体
    const QStringList cjkKeywords = { "CJK",      "WenQuanYi",    "Microsoft YaHei", "SimHei",
                                      "PingFang", "Noto Sans SC", "Source Han Sans" };
    for (const QString &family : QFontDatabase().families()) {
        for (const QString &kw : cjkKeywords) {
            if (family.contains(kw, Qt::CaseInsensitive)) {
                QFont font = QApplication::font();
                font.setFamily(family);
                QApplication::setFont(font);
                soundbridge::LogPrintf(soundbridge::LogLevel::Info, kTag, "CJK font detected: %s",
                                       family.toUtf8().constData());
                return;
            }
        }
    }

    // 方案 C：无系统 CJK 字体，加载捆绑字体
    const int fontId = QFontDatabase::addApplicationFont(":/fonts/NotoSansCJK-Regular.ttc");
    if (fontId >= 0) {
        const QStringList families = QFontDatabase::applicationFontFamilies(fontId);
        if (!families.isEmpty()) {
            QFont font = QApplication::font();
            font.setFamily(families.first());
            QApplication::setFont(font);
            soundbridge::LogPrintf(soundbridge::LogLevel::Info, kTag, "Bundled CJK font loaded: %s",
                                   families.first().toUtf8().constData());
            return;
        }
    }
    soundbridge::LogMessage(soundbridge::LogLevel::Warning, kTag,
                            "No CJK font found, Chinese characters may display incorrectly");
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QCoreApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
    QCoreApplication::setOrganizationName("SoundBridge");
    QCoreApplication::setApplicationName("SoundBridge");
    // 版本真源是根 VERSION，经 cmake/version.cmake 生成为 SB_VERSION（ADR 0023）。
    QCoreApplication::setApplicationVersion(SB_VERSION);

    QApplication a(argc, argv);
    configureRuntimeStorage();
    initSdkLogSystem();
    initCJKFont();

    QFile file(":/style.qss");
    if (file.exists()) {
        if (file.open(QFile::ReadOnly)) {
            const QString styleSheet = QString::fromUtf8(file.readAll());
            a.setStyleSheet(styleSheet);
            file.close();
        } else {
            soundbridge::LogPrintf(soundbridge::LogLevel::Warning, "App",
                                   "Failed to open style sheet: %s",
                                   file.errorString().toUtf8().constData());
        }
    } else {
        soundbridge::LogMessage(soundbridge::LogLevel::Warning, "App", "Style sheet not found");
    }

    MainWindow w;
    w.show();

    return a.exec();
}
