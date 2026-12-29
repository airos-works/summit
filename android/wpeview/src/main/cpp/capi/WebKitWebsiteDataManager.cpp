/**
 * Copyright (C) 2026 Igalia S.L.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

#include "JNI/JNI.h"
#include "JNIMappings.h"
#include "Logging.h"

#include <algorithm>
#include <memory>
#include <set>
#include <string>
#include <wpe/webkit.h>

DECLARE_JNI_CLASS_SIGNATURE(JNIWebKitWebsiteDataManager, "org/wpewebkit/wpe/WebKitWebsiteDataManager");
DECLARE_JNI_CLASS_SIGNATURE(
    JNIWebKitWebsiteDataManagerCallbackHolder, "org/wpewebkit/wpe/WebKitWebsiteDataManager$CallbackHolder");

namespace WebKit {

class JNIWebKitWebsiteDataManagerCallbackHolderCache final
    : public JNI::TypedClass<JNIWebKitWebsiteDataManagerCallbackHolder> {
public:
    JNIWebKitWebsiteDataManagerCallbackHolderCache()
        : JNI::TypedClass<JNIWebKitWebsiteDataManagerCallbackHolder>(true)
        , m_commitResult(getMethod<void(jboolean)>("commitResult"))
    {
    }

    void onResult(JNIWebKitWebsiteDataManagerCallbackHolder callbackHolder, jboolean result) const
    {
        if (!m_commitResult.invoke(callbackHolder, result))
            Logging::logError("cannot call WebKitWebsiteDataManager callback result");
    }

private:
    const JNI::Method<void(jboolean)> m_commitResult; // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
};

static const JNIWebKitWebsiteDataManagerCallbackHolderCache& getJNIWebKitWebsiteDataManagerCallbackHolderCache()
{
    static const JNIWebKitWebsiteDataManagerCallbackHolderCache s_singleton;
    return s_singleton;
}

class JNIWebKitWebsiteDataManagerCache final : public JNI::TypedClass<JNIWebKitWebsiteDataManager> {
public:
    JNIWebKitWebsiteDataManagerCache()
        : JNI::TypedClass<JNIWebKitWebsiteDataManager>(true)
    {
        registerNativeMethods(JNI::NativeMethod<void(jlong, jint, jlong, JNIWebKitWebsiteDataManagerCallbackHolder)>(
                                  "nativeClear", JNIWebKitWebsiteDataManagerCache::nativeClear),
            JNI::NativeMethod<void(jlong)>(
                "nativeClearFavicons", JNIWebKitWebsiteDataManagerCache::nativeClearFavicons),
            JNI::NativeMethod<void(jlong, jint, jstring, JNIWebKitWebsiteDataManagerCallbackHolder)>(
                "nativeRemoveForSite", JNIWebKitWebsiteDataManagerCache::nativeRemoveForSite),
            JNI::NativeMethod<void(jlong, jint, jstring, JNIWebKitWebsiteDataManagerCallbackHolder)>(
                "nativeClearExcept", JNIWebKitWebsiteDataManagerCache::nativeClearExcept));
    }

private:
    static void onClearReady(GObject* object, GAsyncResult* result, gpointer userData)
    {
        std::unique_ptr<JNI::GlobalRef<JNIWebKitWebsiteDataManagerCallbackHolder>> holder(
            static_cast<JNI::GlobalRef<JNIWebKitWebsiteDataManagerCallbackHolder>*>(userData));
        const gboolean clearResult
            = webkit_website_data_manager_clear_finish(WEBKIT_WEBSITE_DATA_MANAGER(object), result, nullptr);
        if (holder)
            commitResult(*holder, clearResult);
    }

    // timeSpanMillis: the data that changed in that many milliseconds up to now; 0 for all of it.
    static void nativeClear(JNIEnv* env, jobject, jlong nativePtr, jint typesToClear, jlong timeSpanMillis,
        JNIWebKitWebsiteDataManagerCallbackHolder callbackHolder)
    {
        auto* holder = callbackHolder
            ? new JNI::GlobalRef<JNIWebKitWebsiteDataManagerCallbackHolder>(env, callbackHolder)
            : nullptr;
        const GTimeSpan timeSpan = timeSpanMillis > 0 ? std::min<gint64>(timeSpanMillis, G_MAXINT64 / 1000) * 1000 : 0;
        webkit_website_data_manager_clear(JNI::from_jlong<WebKitWebsiteDataManager>(nativePtr),
            static_cast<WebKitWebsiteDataTypes>(typesToClear), timeSpan, nullptr, onClearReady, holder);
    }

    // Clears the icons and the addresses of their pages from the database, and the icons that WebKit keeps in memory.
    static void nativeClearFavicons(JNIEnv*, jobject, jlong nativePtr)
    {
        if (auto* database
            = webkit_website_data_manager_get_favicon_database(JNI::from_jlong<WebKitWebsiteDataManager>(nativePtr)))
            webkit_favicon_database_clear(database);
    }

    // Names of website data, one per line.
    static std::set<std::string> namesOf(jstring text)
    {
        // The JNI::String must outlive its content, whose release uses the Java string.
        auto javaText = JNI::String(text);
        auto content = javaText.getContent();
        const std::string lines = content ? content.get() : "";
        std::set<std::string> names;
        size_t start = 0;
        while (start <= lines.size()) {
            size_t end = lines.find('\n', start);
            if (end == std::string::npos)
                end = lines.size();
            if (end > start)
                names.insert(lines.substr(start, end - start));
            start = end + 1;
        }
        return names;
    }

    // A removal of the data of some sites, from the fetch of the data of every site to the end of the removal.
    struct SiteRemoval {
        JNI::GlobalRef<JNIWebKitWebsiteDataManagerCallbackHolder> holder;
        WebKitWebsiteDataTypes types;
        std::set<std::string> sites;
    };

    static void commitResult(const JNI::GlobalRef<JNIWebKitWebsiteDataManagerCallbackHolder>& holder, gboolean result)
    {
        if (holder)
            getJNIWebKitWebsiteDataManagerCallbackHolderCache().onResult(holder.get(), static_cast<jboolean>(result));
    }

    static void onRemoveForSiteReady(GObject* object, GAsyncResult* result, gpointer userData)
    {
        std::unique_ptr<SiteRemoval> removal(static_cast<SiteRemoval*>(userData));
        commitResult(removal->holder,
            webkit_website_data_manager_remove_finish(WEBKIT_WEBSITE_DATA_MANAGER(object), result, nullptr));
    }

    static void onFetchForSiteReady(GObject* object, GAsyncResult* result, gpointer userData)
    {
        std::unique_ptr<SiteRemoval> removal(static_cast<SiteRemoval*>(userData));
        auto* manager = WEBKIT_WEBSITE_DATA_MANAGER(object);
        g_autoptr(GError) error = nullptr;
        GList* allData = webkit_website_data_manager_fetch_finish(manager, result, &error);
        if (error) {
            commitResult(removal->holder, FALSE);
            return;
        }
        // WebKit gives the data of each site in one item, named after the site.
        GList* siteData = nullptr;
        for (GList* item = allData; item; item = g_list_next(item)) {
            auto* data = static_cast<WebKitWebsiteData*>(item->data);
            const char* name = webkit_website_data_get_name(data);
            if (name && removal->sites.count(name))
                siteData = g_list_prepend(siteData, data);
        }
        if (siteData) {
            // WebKit reads the list before this returns.
            auto types = removal->types;
            webkit_website_data_manager_remove(
                manager, types, siteData, nullptr, onRemoveForSiteReady, removal.release());
            g_list_free(siteData);
        } else {
            // WebKit would not call back for an empty list.
            commitResult(removal->holder, TRUE);
        }
        g_list_free_full(allData, reinterpret_cast<GDestroyNotify>(webkit_website_data_unref));
    }

    // A removal of the data of every site but some (the sites a browser keeps signed in to).
    struct ExceptRemoval {
        JNI::GlobalRef<JNIWebKitWebsiteDataManagerCallbackHolder> holder;
        WebKitWebsiteDataTypes types;
        std::set<std::string> keptSites;
    };

    static void onRemoveExceptReady(GObject* object, GAsyncResult* result, gpointer userData)
    {
        std::unique_ptr<ExceptRemoval> removal(static_cast<ExceptRemoval*>(userData));
        commitResult(removal->holder,
            webkit_website_data_manager_remove_finish(WEBKIT_WEBSITE_DATA_MANAGER(object), result, nullptr));
    }

    static void onFetchExceptReady(GObject* object, GAsyncResult* result, gpointer userData)
    {
        std::unique_ptr<ExceptRemoval> removal(static_cast<ExceptRemoval*>(userData));
        auto* manager = WEBKIT_WEBSITE_DATA_MANAGER(object);
        g_autoptr(GError) error = nullptr;
        GList* allData = webkit_website_data_manager_fetch_finish(manager, result, &error);
        if (error) {
            commitResult(removal->holder, FALSE);
            return;
        }
        GList* chosen = nullptr;
        for (GList* item = allData; item; item = g_list_next(item)) {
            auto* data = static_cast<WebKitWebsiteData*>(item->data);
            const char* name = webkit_website_data_get_name(data);
            if (!name || !removal->keptSites.count(name))
                chosen = g_list_prepend(chosen, data);
        }
        if (chosen) {
            auto types = removal->types;
            webkit_website_data_manager_remove(manager, types, chosen, nullptr, onRemoveExceptReady, removal.release());
            g_list_free(chosen);
        } else
            commitResult(removal->holder, TRUE);
        g_list_free_full(allData, reinterpret_cast<GDestroyNotify>(webkit_website_data_unref));
    }

    // keptSites: website data names (as nativeRemoveForSite's site), one per line.
    static void nativeClearExcept(JNIEnv* env, jobject, jlong nativePtr, jint typesToRemove, jstring keptSites,
        JNIWebKitWebsiteDataManagerCallbackHolder callbackHolder)
    {
        auto types = static_cast<WebKitWebsiteDataTypes>(typesToRemove);
        auto* removal = new ExceptRemoval {
            JNI::GlobalRef<JNIWebKitWebsiteDataManagerCallbackHolder>(env, callbackHolder), types, namesOf(keptSites)};
        webkit_website_data_manager_fetch(
            JNI::from_jlong<WebKitWebsiteDataManager>(nativePtr), types, nullptr, onFetchExceptReady, removal);
    }

    static void nativeRemoveForSite(JNIEnv* env, jobject, jlong nativePtr, jint typesToRemove, jstring site,
        JNIWebKitWebsiteDataManagerCallbackHolder callbackHolder)
    {
        auto types = static_cast<WebKitWebsiteDataTypes>(typesToRemove);
        auto* removal = new SiteRemoval {JNI::GlobalRef<JNIWebKitWebsiteDataManagerCallbackHolder>(env, callbackHolder),
            types, namesOf(site)};
        // WebKit has no call that fetches or removes the data of some sites, so this fetches the data of every site.
        webkit_website_data_manager_fetch(
            JNI::from_jlong<WebKitWebsiteDataManager>(nativePtr), types, nullptr, onFetchForSiteReady, removal);
    }
};

static const JNIWebKitWebsiteDataManagerCache& getJNIWebKitWebsiteDataManagerCache()
{
    static const JNIWebKitWebsiteDataManagerCache s_singleton;
    return s_singleton;
}

void configureWebKitWebsiteDataManagerCallbackHolderJNIMappings()
{
    getJNIWebKitWebsiteDataManagerCallbackHolderCache();
}

void configureWebKitWebsiteDataManagerJNIMappings()
{
    getJNIWebKitWebsiteDataManagerCache();
}
} // namespace WebKit
