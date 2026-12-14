// ioquake3-eacp in the browser: the game data the page chose, put where the
// engine reads it before main() runs. A --pre-js (cmake/eacp_web.cmake),
// after eacp's own (CMake/Web/WebGPU.js, which brings up the device, and
// CMake/Web/PersistentStorage.js, which reads ~/.local/share back from the
// browser's IndexedDB).
//
// The engine reads paks with fopen/fseek/fread, so they have to be in a
// synchronous file system, which in a page is the in-memory one:
//
//   - the demo is downloaded by the engine itself (code/eacp/GameData.cpp)
//     into ~/.local/share/Quake3/demoq3/pak0.pk3, which eacp's IDBFS mount
//     keeps for the next visit; nothing to do here;
//   - the player's own Quake III Arena, which the page keeps in an IndexedDB
//     database of its own (GameData.js), is handed over as
//     Module.qeacpGameData, a promise of {kind: 'full', files: [{name, file}]}
//     (Blobs or Files), and each pak is written to /qeacp/full/baseq3/, the
//     fs_basepath the engine is started with (code/eacp/Web.h).
//
// ~/.config (q3config.cfg) and ~/.local/state are kept across visits too:
// code/eacp/Web.cpp links them into ~/.local/share at the start of main(),
// so eacp's one mount and its one write-back keep all three.
//
// The page follows along through Module.qeacpGameDataStatus(kind, fraction,
// heading, detail), as the engine's own setup reports (Web.cpp).

// regression/web/run.mjs's files (a demo to play, an autoexec.cfg), as
// Module.qeacpFiles, [{path, data}]: written once every run dependency is
// met, eacp's IndexedDB read-back of ~/.local/share among them, so that one
// does not hide them under its mount.
if (Array.isArray(Module['qeacpFiles']))
{
    var qeacpRuntimeInitialized = Module['onRuntimeInitialized'];

    Module['onRuntimeInitialized'] = function()
    {
        Module['qeacpFiles'].forEach(function(entry)
        {
            FS.mkdirTree(entry.path.substring(0, entry.path.lastIndexOf('/')));
            FS.writeFile(entry.path, entry.data);
        });

        if (qeacpRuntimeInitialized)
            qeacpRuntimeInitialized();
    };
}

Module['preRun'] = [].concat(Module['preRun'] || [], [function()
{
    var fullGameDirectory = '/qeacp/full/baseq3';

    var status = function(kind, fraction, heading, detail)
    {
        try
        {
            if (typeof Module['qeacpGameDataStatus'] === 'function')
                Module['qeacpGameDataStatus'](kind, fraction, heading, detail || '');
        }
        catch (e) {}
    };

    var report = function(text)
    {
        (Module['printErr'] || console.error)(text);
    };

    var choice = Module['qeacpGameData'];

    if (!choice)
        return;

    addRunDependency('qeacp-gamedata');

    var load = async function()
    {
        var data = await choice;

        if (!data || data.kind !== 'full' || !Array.isArray(data.files))
            return;

        FS.mkdirTree(fullGameDirectory);

        var total = data.files.reduce(function(sum, entry) { return sum + entry.file.size; }, 0);
        var done = 0;

        for (var i = 0; i < data.files.length; ++i)
        {
            var entry = data.files[i];
            status('progress', total ? done / total : 0, 'Reading your Quake III Arena files',
                   entry.name);

            var buffer = await entry.file.arrayBuffer();

            // canOwn: the in-memory file keeps this buffer rather than a copy
            FS.writeFile(fullGameDirectory + '/' + entry.name, new Uint8Array(buffer), {canOwn: true});
            done += buffer.byteLength;
        }

        status('progress', 1, 'Reading your Quake III Arena files', '');
        console.log('ioquake3: your Quake III Arena files are in ' + fullGameDirectory + ' ('
                    + data.files.length + ' paks, ' + total + ' bytes)');
    };

    load().catch(function(error)
    {
        report('ioquake3: could not read your Quake III Arena files: ' + (error && error.message || error));
        status('error', -1, 'Could not read your Quake III Arena files', String(error && error.message || error));
    }).finally(function()
    {
        removeRunDependency('qeacp-gamedata');
    });
}]);
