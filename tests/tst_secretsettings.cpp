#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

#include <core/secretsettings.h>

using namespace octograb;

class TstSecretSettings : public QObject
{
    Q_OBJECT
private slots:
    void migratesAndClears()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString file = root.filePath("settings.ini");
        const QString key = "download/proxyPassword";
        const QString password = QStringLiteral(" 测试 /@ 123 ");
        {
            QSettings settings(file, QSettings::IniFormat);
            settings.setValue(key, password);
            QCOMPARE(readSecret(settings, key).value_or(QString()), password);
            const QVariant value = settings.value(key);
            QCOMPARE(value.metaType().id(), QMetaType::QByteArray);
            QVERIFY(!value.toByteArray().contains(password.toUtf8()));
        }
        QSettings settings(file, QSettings::IniFormat);
        QCOMPARE(readSecret(settings, key).value_or(QString()), password);
        QVERIFY(writeSecret(settings, key, "replacement"));
        QCOMPARE(readSecret(settings, key).value_or(QString()), QStringLiteral("replacement"));
        settings.setValue(key, QByteArray("corrupt"));
        QVERIFY(!readSecret(settings, key));
        QVERIFY(writeSecret(settings, key, {}));
        QVERIFY(!settings.contains(key));
    }
};

QTEST_GUILESS_MAIN(TstSecretSettings)
#include "tst_secretsettings.moc"
