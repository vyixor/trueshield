#pragma once
#include <QString>
#include <QJsonObject>
#include <QJsonDocument>
#include <QFile>
#include <QLocale>
#include <QCoreApplication>

static const QString LANG_FILE = "lang.json";

// Returns "fr" or "en"
inline QString loadOrCreateLangSetting() {
    QString appDir = QCoreApplication::applicationDirPath();
    QString filePath = appDir + "/" + LANG_FILE;

    QFile file(filePath);

    if (file.exists()) {
        // File found — read it
        if (file.open(QFile::ReadOnly)) {
            QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
            file.close();
            QString lang = doc.object().value("language").toString().toLower();
            // Only accept known values, fall back to "en" for anything else
            if (lang == "fr" || lang == "en") return lang;
        }
        // File exists but is unreadable or malformed — fall through to default
    }

    // File not found — detect system language and create it
    QString systemLang = QLocale::system().name(); // e.g. "fr_FR", "en_US"
    QString lang = systemLang.startsWith("fr") ? "fr" : "en";

    // Write the file
    QJsonObject obj;
    obj["language"] = lang;
    if (file.open(QFile::WriteOnly)) {
        file.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
        file.close();
    }

    return lang;
}


// Saves chosen language ("en" or "fr") to lang.json
inline void saveLangSetting(const QString &lang) {
    QString appDir = QCoreApplication::applicationDirPath();
    QString filePath = appDir + "/" + LANG_FILE;

    QFile file(filePath);
    QJsonObject obj;
    obj["language"] = lang;

    if (file.open(QFile::WriteOnly)) {
        file.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
        file.close();
    }
}