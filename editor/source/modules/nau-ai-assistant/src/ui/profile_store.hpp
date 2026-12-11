// profile_store.hpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.
//
// Pure provider-profile persistence over QSettings (no wincred, no backend, no
// QCoreApplication) - kept header-only so it can be unit-tested with a
// file-based QSettings.

#pragma once

#include "ui/nau_ai_assistant_settings.hpp"

#include <QHash>
#include <QRegularExpression>
#include <QSettings>
#include <QUuid>
#include <QVector>


namespace Nau::AiProfiles
{
    inline constexpr const char* kProfilesGroup = "AiAssistant/Profiles";
    inline constexpr const char* kActiveProfileKey = "AiAssistant/ActiveProfile";
    inline constexpr const char* kTokenLimitKey = "AiAssistant/TokenLimit";
    inline constexpr const char* kLegacyBaseUrlKey = "AiAssistant/BaseUrl";
    inline constexpr const char* kLegacyModelKey = "AiAssistant/Model";
    inline constexpr const char* kLegacyQualityKey = "AiAssistant/Quality";
    inline constexpr int kDefaultTokenLimit = 128000;


    // Derives a human-readable profile name from an OpenAI-compatible base URL,
    // e.g. "https://api.deepseek.com" -> "DeepSeek".
    inline QString deriveProfileName(const QString& baseUrl)
    {
        QString host = baseUrl;
        host.remove(QRegularExpression(QStringLiteral("^https?://")));
        host = host.section('/', 0, 0);
        host.remove(QRegularExpression(QStringLiteral(":\\d+$")));
        if (host.startsWith(QStringLiteral("api."))) {
            host = host.mid(4);
        }

        const QString label = host.section('.', 0, 0).toLower();
        if (label.isEmpty()) {
            return QStringLiteral("Default");
        }

        static const QHash<QString, QString> known = {
            {QStringLiteral("deepseek"), QStringLiteral("DeepSeek")},
            {QStringLiteral("openai"), QStringLiteral("OpenAI")},
            {QStringLiteral("ollama"), QStringLiteral("Ollama")},
            {QStringLiteral("anthropic"), QStringLiteral("Anthropic")},
            {QStringLiteral("localhost"), QStringLiteral("Local Ollama")},
        };
        if (known.contains(label)) {
            return known.value(label);
        }

        QString result = label;
        result[0] = result[0].toUpper();
        return result;
    }


    inline QString profileGroup(const QString& id)
    {
        return QStringLiteral("%1/%2").arg(QLatin1String(kProfilesGroup), id);
    }


    inline AiProfile readProfile(QSettings& settings, const QString& id)
    {
        AiProfile profile;
        profile.id = id;
        settings.beginGroup(profileGroup(id));
        profile.name = settings.value("name").toString();
        profile.baseUrl = settings.value("baseUrl").toString();
        profile.model = settings.value("model").toString();
        profile.quality = settings.value("quality", 1).toInt();
        settings.endGroup();
        return profile;
    }


    inline void writeProfile(QSettings& settings, const AiProfile& profile)
    {
        settings.beginGroup(profileGroup(profile.id));
        settings.setValue("name", profile.name);
        settings.setValue("baseUrl", profile.baseUrl);
        settings.setValue("model", profile.model);
        settings.setValue("quality", profile.quality);
        settings.endGroup();
    }


    inline QVector<AiProfile> loadProfiles(QSettings& settings)
    {
        settings.beginGroup(QLatin1String(kProfilesGroup));
        const QStringList ids = settings.childGroups();
        settings.endGroup();

        QVector<AiProfile> result;
        result.reserve(ids.size());
        for (const QString& id : ids) {
            result.push_back(readProfile(settings, id));
        }
        return result;
    }


    inline QString activeProfileId(QSettings& settings)
    {
        return settings.value(QLatin1String(kActiveProfileKey)).toString();
    }


    inline void setActiveProfileId(QSettings& settings, const QString& id)
    {
        settings.setValue(QLatin1String(kActiveProfileKey), id);
    }


    // Moves the legacy single-profile keys (BaseUrl/Model/Quality) into a new
    // "Default" profile and makes it active. The global token limit is kept.
    // Returns the id of the migrated profile, or an empty string if there was
    // nothing to migrate.
    inline QString migrateLegacyKeys(QSettings& settings)
    {
        if (!settings.contains(QLatin1String(kLegacyBaseUrlKey))) {
            return {};
        }

        const QString baseUrl = settings.value(QLatin1String(kLegacyBaseUrlKey)).toString();
        const QString model = settings.value(QLatin1String(kLegacyModelKey)).toString();
        const int quality = settings.value(QLatin1String(kLegacyQualityKey), 1).toInt();

        AiProfile profile;
        profile.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        profile.name = deriveProfileName(baseUrl);
        profile.baseUrl = baseUrl.isEmpty() ? QStringLiteral("https://api.deepseek.com") : baseUrl;
        profile.model = model.isEmpty() ? QStringLiteral("deepseek-chat") : model;
        profile.quality = quality;

        writeProfile(settings, profile);
        setActiveProfileId(settings, profile.id);

        settings.remove(QLatin1String(kLegacyBaseUrlKey));
        settings.remove(QLatin1String(kLegacyModelKey));
        settings.remove(QLatin1String(kLegacyQualityKey));

        return profile.id;
    }


    inline void ensureDefaultProfiles(QSettings& settings)
    {
        if (!loadProfiles(settings).isEmpty()) {
            return;
        }

        AiProfile deepseek;
        deepseek.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        deepseek.name = QStringLiteral("DeepSeek");
        deepseek.baseUrl = QStringLiteral("https://api.deepseek.com");
        deepseek.model = QStringLiteral("deepseek-chat");
        deepseek.quality = 1;
        writeProfile(settings, deepseek);

        AiProfile ollama;
        ollama.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        ollama.name = QStringLiteral("Local Ollama");
        ollama.baseUrl = QStringLiteral("http://localhost:11434/v1");
        ollama.model = QStringLiteral("llama3.2");
        ollama.quality = 1;
        writeProfile(settings, ollama);

        setActiveProfileId(settings, deepseek.id);
    }


    // Renames legacy "Default" profiles (created by the pre-deriveProfileName
    // migration) to a name derived from their base URL. Idempotent.
    inline void fixLegacyDefaultName(QSettings& settings)
    {
        for (const auto& profile : loadProfiles(settings)) {
            if (profile.name == QStringLiteral("Default") && !profile.baseUrl.isEmpty()) {
                AiProfile updated = profile;
                updated.name = deriveProfileName(profile.baseUrl);
                writeProfile(settings, updated);
            }
        }
    }
}  // namespace Nau::AiProfiles
