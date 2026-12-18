// nau_ai_assistant_settings.hpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.
//
// Provider profiles (multiple OpenAI-compatible endpoints) and their storage:
// QSettings for non-secret fields, Windows Credential Manager for API keys.

#pragma once

#include <QString>
#include <QVector>

#include <string>


// ** AiProfile
//
// A named OpenAI-compatible endpoint. The API key is NOT stored here - it lives
// in the Windows Credential Manager under target "NauEditor/AiAssistant/<id>".

struct AiProfile
{
    QString id;          // Stable QUuid string, used as the storage key.
    QString name;        // Display name, e.g. "DeepSeek", "Local Ollama".
    QString baseUrl;     // OpenAI-compatible endpoint.
    QString model;       // Model name.
    int quality = 1;     // Quality preset index (Fast/Balanced/Creative).
};


// ** AiAssistantSettingsStorage

class AiAssistantSettingsStorage
{
public:
    static QVector<AiProfile> profiles();
    static AiProfile activeProfile();
    static void setActiveProfile(const QString& id);

    static void saveProfile(const AiProfile& profile);  // upsert by id
    static void removeProfile(const QString& id);

    static QString apiKeyFor(const QString& profileId);
    static void saveApiKey(const QString& profileId, const QString& key);

    static int tokenLimit();
    static void setTokenLimit(int limit);

    // Returns an empty string on success or a human-readable error otherwise.
    static QString testConnection(const AiProfile& profile, const QString& apiKey);

private:
    // One-time migration from the legacy single-profile keys + creation of the
    // default presets when no profiles exist.
    static void ensureInitialized();
    static QString credentialTarget(const QString& profileId);
};
