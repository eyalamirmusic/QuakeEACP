// ioquake3-eacp in the browser: which game data the page starts the engine
// on, and the player's own Quake III Arena files kept between visits. A page
// script (index.html loads it), not an Emscripten library: the choice is made
// before the engine is loaded, and handed to it as the engine's arguments
// (`+set qeacp_dataSetup demo|full`, code/eacp/GameData.cpp) and, for the full
// game, as Module.qeacpGameData, which code/eacp/web/Storage.js waits for
// before main() and writes into the in-memory file system.
//
//   - The demo: id Software's Q3A demo pak, which the engine downloads from
//     archive.org itself on the first visit (never from here: it is not ours
//     to host) and keeps in ~/.local/share, eacp's IndexedDB mount.
//   - The full game: the player's own pak0.pk3 ... pak8.pk3 (and any other
//     .pk3 of their baseq3), picked with a file input (several files, or a
//     whole folder) or dropped on the page. Kept in an IndexedDB database of
//     its own ("ioquake3-gamedata"), one record per pak as a Blob and a
//     manifest written last, so a store that broke off has no manifest and is
//     never used.
//
// window.QeacpGameData is the page's handle on all of it.

(() => {
    'use strict';

    const databaseName = 'ioquake3-gamedata';
    const choiceKey = 'ioquake3.gameData';

    // eacp's mount of ~/.local/share (CMake/Web/PersistentStorage.js): IDBFS
    // names the database after the mount point and keys each file by its path
    const homeDatabase = '/home/web_user/.local/share';
    const demoPakPath = homeDatabase + '/Quake3/demoq3/pak0.pk3';
    const demoPakSize = 46853694;

    const request = req => new Promise((resolve, reject) => {
        req.onsuccess = () => resolve(req.result);
        req.onerror = event => {
            event.preventDefault();
            reject(req.error);
        };
    });

    const open = () => {
        const req = indexedDB.open(databaseName, 1);
        req.onupgradeneeded = () => {
            req.result.createObjectStore('paks');
            req.result.createObjectStore('meta');
        };
        return request(req);
    };

    // One request in a transaction of its own, resolved once that transaction
    // has committed (a put is on disk, not just queued).
    const inTransaction = (db, store, mode, makeRequest) => new Promise((resolve, reject) => {
        const transaction = db.transaction(store, mode);
        let result;
        const req = makeRequest(transaction.objectStore(store));
        req.onsuccess = () => { result = req.result; };
        transaction.oncomplete = () => resolve(result);
        transaction.onabort = transaction.onerror = event => {
            event.preventDefault();
            reject(transaction.error || req.error);
        };
    });

    // Deletes a database: 'deleted', 'blocked' when another tab still holds it
    // open after a few seconds (the deletion then waits for that tab to
    // close, which can be never), or the error's text. Never hangs.
    const deleteDatabase = name => new Promise(resolve => {
        let settled = false;
        let timer = 0;
        const settle = outcome => {
            if (settled) return;
            settled = true;
            clearTimeout(timer);
            resolve(outcome);
        };
        try {
            const req = indexedDB.deleteDatabase(name);
            req.onsuccess = () => settle('deleted');
            req.onerror = event => {
                event.preventDefault();
                settle(describe(req.error));
            };
            req.onblocked = () => {
                timer = setTimeout(() => settle('blocked'), 4000);
            };
        } catch (e) {
            settle(describe(e));
        }
    });

    const describe = error => {
        if (!error) return 'unknown error';
        if (error.name === 'QuotaExceededError') return 'the browser has no room for them';
        return error.message || String(error);
    };

    const megabytes = bytes => (bytes / (1024 * 1024)).toFixed(1) + ' MB';

    // The paks of a picked list, a folder or a drop: every .pk3 of a baseq3
    // folder, or at the top of what was picked when no baseq3 folder is in it.
    // Paths come from webkitRelativePath (a folder input) or a dropped
    // directory's own walk.
    const selectPaks = entries => {
        const paks = new Map();
        const inBaseq3 = entries.some(e => /(^|\/)baseq3\/[^/]+\.pk3$/i.test(e.path));

        for (const entry of entries) {
            const parts = entry.path.split('/');
            const name = parts[parts.length - 1];

            if (!/\.pk3$/i.test(name)) continue;
            if (inBaseq3 && !/^baseq3$/i.test(parts[parts.length - 2] || '')) continue;

            // the engine looks paks up by lower-case name (FS_CheckPak0 and
            // the point release's paks are pak0 ... pak8)
            paks.set(name.toLowerCase(), entry.file);
        }

        return paks;
    };

    // A dropped folder: its files, walked with the entries API (every
    // browser's, Safari's included).
    const walkDropped = async dataTransfer => {
        const out = [];
        const readAll = reader => new Promise((resolve, reject) => {
            const all = [];
            const next = () => reader.readEntries(batch => {
                if (!batch.length) return resolve(all);
                all.push(...batch);
                next();
            }, reject);
            next();
        });
        const visit = async (entry, prefix) => {
            if (entry.isFile) {
                const file = await new Promise((resolve, reject) => entry.file(resolve, reject));
                out.push({path: prefix + entry.name, file});
            } else if (entry.isDirectory) {
                for (const child of await readAll(entry.createReader()))
                    await visit(child, prefix + entry.name + '/');
            }
        };

        const items = Array.from(dataTransfer.items || []);
        const roots = items.map(item => item.webkitGetAsEntry && item.webkitGetAsEntry()).filter(Boolean);

        if (roots.length) {
            for (const root of roots) await visit(root, '');
        } else {
            for (const file of Array.from(dataTransfer.files || []))
                out.push({path: file.name, file});
        }

        return out;
    };

    const fromInput = fileList => Array.from(fileList || []).map(file => ({
        path: file.webkitRelativePath || file.name,
        file,
    }));

    const api = {
        megabytes,
        describe,

        // The choice remembered from the last visit: 'demo', 'full' or null.
        remembered() {
            try {
                return localStorage.getItem(choiceKey);
            } catch (e) {
                return null;
            }
        },

        remember(choice) {
            try {
                if (choice) localStorage.setItem(choiceKey, choice);
                else localStorage.removeItem(choiceKey);
            } catch (e) {}
        },

        // Whether the demo pak is in eacp's IDBFS database already (the engine
        // then downloads nothing).
        async demoStored() {
            if (typeof indexedDB === 'undefined') return false;
            try {
                if (typeof indexedDB.databases === 'function') {
                    const databases = await indexedDB.databases();
                    if (!databases.some(db => db.name === homeDatabase)) return false;
                }
                const db = await request(indexedDB.open(homeDatabase));
                try {
                    if (!db.objectStoreNames.contains('FILE_DATA')) return false;
                    const entry = await inTransaction(db, 'FILE_DATA', 'readonly', store => store.get(demoPakPath));
                    return !!(entry && entry.contents && entry.contents.byteLength === demoPakSize);
                } finally {
                    db.close();
                }
            } catch (e) {
                return false;
            }
        },

        // The stored full game, if it is whole: {files: [{name, size}], total},
        // or null.
        async stored() {
            if (typeof indexedDB === 'undefined') return null;
            try {
                const db = await open();
                try {
                    const manifest = await inTransaction(db, 'meta', 'readonly', store => store.get('manifest'));
                    if (!manifest || manifest.version !== 1 || !Array.isArray(manifest.files)) return null;
                    return manifest;
                } finally {
                    db.close();
                }
            } catch (e) {
                return null;
            }
        },

        // The stored paks, read for the engine: [{name, file: Blob}]. Each is
        // held to the size the manifest gives it.
        async load() {
            const db = await open();
            try {
                const manifest = await inTransaction(db, 'meta', 'readonly', store => store.get('manifest'));
                if (!manifest) throw new Error('nothing is stored');
                const files = [];
                for (const entry of manifest.files) {
                    const blob = await inTransaction(db, 'paks', 'readonly', store => store.get(entry.name));
                    if (!blob || blob.size !== entry.size)
                        throw new Error(entry.name + ' is missing or the wrong size');
                    files.push({name: entry.name, file: blob});
                }
                return files;
            } finally {
                db.close();
            }
        },

        // Keeps the player's paks: from an <input type=file> list or a drop
        // (DataTransfer). Returns {files: [{name, file}], stored, why}: the
        // paks to play this visit, and whether they are also kept. Throws when
        // there is no pak0.pk3 among them.
        async add(source, onProgress = () => {}) {
            const entries = source instanceof DataTransfer ? await walkDropped(source) : fromInput(source);
            const paks = selectPaks(entries);

            if (!paks.has('pak0.pk3'))
                throw new Error('There is no pak0.pk3 among them: choose the paks of your Quake III ' +
                                'Arena baseq3 folder (pak0.pk3 to pak8.pk3), or that folder itself.');

            const files = [...paks].sort(([a], [b]) => a.localeCompare(b))
                .map(([name, file]) => ({name, file}));
            const total = files.reduce((sum, f) => sum + f.file.size, 0);

            // Asked for before a large store; the answer is the browser's
            // (Safari and Chrome may grant it, or not, by their own measure)
            try { await navigator.storage?.persist?.(); } catch (e) {}

            try {
                const estimate = await navigator.storage?.estimate?.();
                if (estimate && estimate.quota - estimate.usage < total + (64 << 20))
                    throw new DOMException('not enough room', 'QuotaExceededError');

                const db = await open();
                try {
                    // the manifest goes first and comes back last, so what is
                    // read is always a whole set
                    await inTransaction(db, 'meta', 'readwrite', store => store.delete('manifest'));
                    await inTransaction(db, 'paks', 'readwrite', store => store.clear());
                    let done = 0;
                    for (const {name, file} of files) {
                        onProgress(done / total, name);
                        // a Blob of its own, not the File: a picked File can
                        // refer to a file the browser may not read again
                        const blob = new Blob([await file.arrayBuffer()]);
                        await inTransaction(db, 'paks', 'readwrite', store => store.put(blob, name));
                        done += file.size;
                    }
                    onProgress(1, '');
                    await inTransaction(db, 'meta', 'readwrite', store => store.put({
                        version: 1,
                        files: files.map(f => ({name: f.name, size: f.file.size})),
                        total,
                    }, 'manifest'));
                } finally {
                    db.close();
                }
                return {files, stored: true, why: ''};
            } catch (e) {
                console.warn('ioquake3: your Quake III Arena files are used for this visit only: ' + describe(e));
                await api.forget().catch(() => {});
                return {files, stored: false, why: describe(e)};
            }
        },

        async forget() {
            if (typeof indexedDB === 'undefined') return;
            await deleteDatabase(databaseName);
        },

        // Everything this page keeps: the full game, the remembered choice and
        // eacp's ~/.local/share - the demo, a partial download, the config
        // (q3config.cfg, through the link code/eacp/Web.cpp makes) and the
        // rest of the home path - plus the page's own settings (extraKeys,
        // index.html's). Only what is named here: the origin (a github.io
        // user's) may be shared with other sites, whose storage is theirs.
        //
        // Run it before the engine is loaded: a running engine holds its
        // database open and writes everything back as the page goes.
        //
        // Returns [{what, outcome}], outcome 'deleted', 'none' (there was
        // nothing), 'blocked' (another tab holds it open) or an error text.
        async clearAll(extraKeys = []) {
            const report = [];

            for (const key of [choiceKey, ...extraKeys]) {
                let had = false;
                try {
                    had = localStorage.getItem(key) !== null;
                    localStorage.removeItem(key);
                    report.push({what: 'setting ' + key, outcome: had ? 'deleted' : 'none'});
                } catch (e) {
                    report.push({what: 'setting ' + key, outcome: describe(e)});
                }
            }

            if (typeof indexedDB === 'undefined') {
                report.push({what: 'IndexedDB', outcome: 'none'});
                return report;
            }

            const labels = [
                [homeDatabase, 'the downloaded demo, a partial download and the game\'s settings (' +
                               homeDatabase + ')'],
                [databaseName, 'your own Quake III Arena files (' + databaseName + ')'],
            ];

            let existing = null;
            try {
                if (typeof indexedDB.databases === 'function')
                    existing = new Set((await indexedDB.databases()).map(db => db.name));
            } catch (e) {}

            for (const [name, label] of labels) {
                if (existing && !existing.has(name)) {
                    report.push({what: label, outcome: 'none'});
                    continue;
                }
                report.push({what: label, outcome: await deleteDatabase(name)});
            }

            return report;
        },
    };

    window.QeacpGameData = api;
})();
