// nau_ai_assistant_settings.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.

#include "nau_ai_assistant_settings.hpp"

#include "backend/openai_compatible_backend.hpp"
#include "ui/nau_credential_storage.hpp"
#include "ui/profile_store.hpp"

#include <QCoreApplication>
#include <QDebug>
#include <QSettings>
#include <QUuid>

#include <mutex>


namespace
{
    const char* legacyCredentialTarget = "NauEditor/AiAssistant/ApiKey";

    std::mutex g_mutex;
    bool g_initialized = false;

    // In-memory cache of profiles + active id, invalidated on mutation, so the
    // hot path (panel refresh, syncBackendConfig) does not re-read the registry
    // and the credential manager on every call.
    QVector<AiProfile> g_profilesCache;
    QString g_activeIdCache;
    bool g_profilesCacheValid = false;

    void invalidateCache()
    {
        g_profilesCacheValid = false;
    }
}  // namespace


// ** AiAssistantSettingsStorage

void AiAssistantSettingsStorage::ensureInitialized()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_initialized) {
        return;
    }
    g_initialized = true;

    QSettings settings;
    const QString migratedId = Nau::AiProfiles::migrateLegacyKeys(settings);
    if (!migratedId.isEmpty()) {
        // Move the legacy API key to the new per-profile credential target.
        const std::string legacyKey = NauCredentialStorage::readSecret(legacyCredentialTarget);
        if (!legacyKey.empty()) {
            const std::string newTarget = "NauEditor/AiAssistant/" + migratedId.toStdString();
            NauCredentialStorage::storeSecret(newTarget, legacyKey);
            NauCredentialStorage::deleteSecret(legacyCredentialTarget);
        }
    }
    Nau::AiProfiles::ensureDefaultProfiles(settings);
    Nau::AiProfiles::fixLegacyDefaultName(settings);
}

QString AiAssistantSettingsStorage::credentialTarget(const QString& profileId)
{
    return QStringLiteral("NauEditor/AiAssistant/%1").arg(profileId);
}

QVector<AiProfile> AiAssistantSettingsStorage::profiles()
{
    ensureInitialized();
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_profilesCacheValid) {
        return g_profilesCache;
    }
    QSettings settings;
    g_profilesCache = Nau::AiProfiles::loadProfiles(settings);
    g_activeIdCache = Nau::AiProfiles::activeProfileId(settings);
    g_profilesCacheValid = true;
    return g_profilesCache;
}

AiProfile AiAssistantSettingsStorage::activeProfile()
{
    ensureInitialized();
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_profilesCacheValid) {
        QSettings settings;
        g_profilesCache = Nau::AiProfiles::loadProfiles(settings);
        g_activeIdCache = Nau::AiProfiles::activeProfileId(settings);
        g_profilesCacheValid = true;
    }

    if (!g_activeIdCache.isEmpty()) {
        for (const auto& profile : g_profilesCache) {
            if (profile.id == g_activeIdCache) {
                return profile;
            }
        }
    }
    return g_profilesCache.isEmpty() ? AiProfile{} : g_profilesCache.first();
}

void AiAssistantSettingsStorage::setActiveProfile(const QString& id)
{
    QSettings settings;
    Nau::AiProfiles::setActiveProfileId(settings, id);
    std::lock_guard<std::mutex> lock(g_mutex);
    g_activeIdCache = id;
    g_profilesCacheValid = false;
}

void AiAssistantSettingsStorage::saveProfile(const AiProfile& profile)
{
    QSettings settings;
    Nau::AiProfiles::writeProfile(settings, profile);

    if (Nau::AiProfiles::activeProfileId(settings).isEmpty()) {
        Nau::AiProfiles::setActiveProfileId(settings, profile.id);
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    invalidateCache();
}

void AiAssistantSettingsStorage::removeProfile(const QString& id)
{
    QSettings settings;
    settings.remove(Nau::AiProfiles::profileGroup(id));
    NauCredentialStorage::deleteSecret(credentialTarget(id).toStdString());

    if (Nau::AiProfiles::activeProfileId(settings) == id) {
        Nau::AiProfiles::setActiveProfileId(settings, QString());
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    invalidateCache();
}

QString AiAssistantSettingsStorage::apiKeyFor(const QString& profileId)
{
    return QString::fromStdString(NauCredentialStorage::readSecret(credentialTarget(profileId).toStdString()));
}

void AiAssistantSettingsStorage::saveApiKey(const QString& profileId, const QString& key)
{
    if (key.isEmpty()) {
        NauCredentialStorage::deleteSecret(credentialTarget(profileId).toStdString());
        return;
    }
    if (!NauCredentialStorage::storeSecret(credentialTarget(profileId).toStdString(), key.toStdString())) {
        qWarning() << "AI Assistant: failed to store the API key in the credential manager";
    }
}

int AiAssistantSettingsStorage::tokenLimit()
{
    ensureInitialized();
    QSettings settings;
    return settings.value(QLatin1String(Nau::AiProfiles::kTokenLimitKey), Nau::AiProfiles::kDefaultTokenLimit).toInt();
}

void AiAssistantSettingsStorage::setTokenLimit(int limit)
{
    QSettings settings;
    settings.setValue(QLatin1String(Nau::AiProfiles::kTokenLimitKey), limit);
}

QString AiAssistantSettingsStorage::testConnection(const AiProfile& profile, const QString& apiKey)
{
    AgentBackendConfig config;
    config.baseUrl = profile.baseUrl.toStdString();
    config.apiKey = apiKey.toStdString();
    config.model = profile.model.toStdString();

    return QString::fromStdString(OpenAiCompatibleBackend::checkConnection(config));
}
