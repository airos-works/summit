function requestResult(request) {
    return new Promise((resolve, reject) => {
        request.onsuccess = () => resolve(request.result);
        request.onerror = () => reject(request.error);
    });
}

// Run with a value on the old install, then without one after upgrading.
async function migrationStorage(value) {
    const request = indexedDB.open('origin-migration', 1);
    request.onupgradeneeded = () => request.result.createObjectStore('preferences');
    const database = await requestResult(request);
    try {
        const cache = await caches.open('origin-migration');
        const key = 'https://origin-migration.invalid/cached';
        const root = await navigator.storage.getDirectory();
        const file = await root.getFileHandle('settings.txt', {create: value !== undefined});
        if (value !== undefined) {
            await chrome.storage.local.set({fixture: value});
            localStorage.setItem('fixture', value);
            const write = database.transaction('preferences', 'readwrite');
            write.objectStore('preferences').put(value, 'fixture');
            await new Promise((resolve, reject) => {
                write.oncomplete = resolve;
                write.onabort = () => reject(write.error);
            });
            await cache.put(key, new Response(value));
            const stream = await file.createWritable();
            await stream.write(value);
            await stream.close();
        }
        const transaction = database.transaction('preferences');
        const idb = await requestResult(transaction.objectStore('preferences').get('fixture'));
        const savedFile = await file.getFile();
        return {
            origin: location.origin,
            extension: (await chrome.storage.local.get('fixture')).fixture,
            local: localStorage.getItem('fixture'),
            indexedDB: idb,
            cache: await (await cache.match(key))?.text(),
            file: await savedFile.text(),
            fileLastModified: savedFile.lastModified
        };
    } finally {
        database.close();
    }
}
