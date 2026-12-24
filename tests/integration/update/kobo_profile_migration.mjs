// The move from the beta 10 profile in .adds/kobalt to userdata/. Each case
// starts from its own device folder and runs the worker as the bootstrap
// (start) and the reader after its first page (finish-migration) do.
import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { chmod, lstat, mkdir, mkdtemp, readFile, readdir, rename, rm, symlink, writeFile } from 'node:fs/promises';
import { dirname, join } from 'node:path';

const [worker, build] = process.argv.slice(2);

// Every entry of the legacy profile, with the name it gets in userdata/.
const profile = {
    'reader-settings.json': 'settings.json',
    'kobalt.sqlite': 'kobalt.sqlite',
    'kobalt.sqlite-wal': 'kobalt.sqlite-wal',
    'kobalt.sqlite-shm': 'kobalt.sqlite-shm',
    'kobalt.sqlite-journal': 'kobalt.sqlite-journal',
    'kosync.json': 'kosync.json',
    'reading-speed.json': 'reading-speed.json',
    'last-boot.json': 'last-boot.json',
    'userstyle.css': 'userstyle.css',
    [`${'0123456789abcdef'.repeat(4)}.json`]: `${'0123456789abcdef'.repeat(4)}.json`,
    'annotations/book/highlights.json': 'annotations/book/highlights.json',
    'custom-pins/pin.svg': 'custom-pins/pin.svg',
    'backups/reader-settings.json.bak': 'backups/reader-settings.json.bak',
    'migration-backup/library.json': 'migration-backup/library.json',
};
// Entries the reader still reads at the root, or that Kobalt does not own.
const root = [
    'config.json',
    'dictionaries/words.ifo',
    'providers/example/qt5.so',
    'screensaver/overlay.png',
    'wallpapers/wallpaper.png',
    'scenarios/scenarios.json',
    'diagnostics/events.jsonl',
    'crash-reporting/report.txt',
    'diagnostics-enabled',
    'startup-removed.txt',
    'uninstall',
    '.initialized',
    'assets/manifest.json',
    'cache/sleep-screen.png',
    'notes.txt',
    'ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789.json',
];
const disposable = ['.blaze-cache-v1/book.cache', '.cache-blaze/book.cache', '.reading-history.lock'];
const kept = 'userdata/backups/legacy-profile/';

async function device(files) {
    const folder = await mkdtemp(join(build, 'profile-migration-'));
    await mkdir(join(folder, 'releases/current'), { recursive: true });
    for (const path of files) await put(folder, path, `original ${path}`);
    return folder;
}
async function put(folder, path, contents) {
    await mkdir(dirname(join(folder, path)), { recursive: true });
    await writeFile(join(folder, path), contents);
}
const read = (folder, path) => readFile(join(folder, path), 'utf8');
const exists = (folder, path) => lstat(join(folder, path)).then(() => true, () => false);
const run = (op, folder) => execFileSync(worker, [op, folder], { encoding: 'utf8', stdio: 'pipe' }).trim();
const fails = (op, folder) => assert.throws(() => run(op, folder), undefined, `${op} should fail`);
const top = path => path.split('/')[0];

async function check(name, test) {
    try {
        await test();
    } catch (error) {
        error.message = `${name}: ${error.message}`;
        throw error;
    }
}

await check('a legacy profile is copied, then moved into backups after the first page', async () => {
    const folder = await device([...Object.keys(profile), ...root, ...disposable]);
    assert.equal(run('start', folder), 'current');
    for (const [from, to] of Object.entries(profile))
        assert.equal(await read(folder, 'userdata/' + to), `original ${from}`, to);
    for (const path of [...root, ...disposable])
        assert.equal(await exists(folder, 'userdata/' + top(path)), false, path);
    assert.equal(await exists(folder, 'releases/.legacy-profile'), false);
    // Until the reader shows a page, a downgrade still finds every original.
    for (const path of [...Object.keys(profile), ...root, ...disposable])
        assert.equal(await read(folder, path), `original ${path}`, path);
    assert.equal(await exists(folder, 'userdata/.legacy-profile-pending'), true);
    // A second start keeps the copy and the originals.
    await put(folder, 'userdata/settings.json', 'changed by the reader');
    assert.equal(run('start', folder), 'current');
    assert.equal(await read(folder, 'userdata/settings.json'), 'changed by the reader');
    assert.equal(await read(folder, 'reader-settings.json'), 'original reader-settings.json');

    assert.equal(run('finish-migration', folder), '');
    for (const path of Object.keys(profile)) {
        assert.equal(await read(folder, kept + path), `original ${path}`, path);
        assert.equal(await exists(folder, top(path)), false, path);
    }
    for (const path of disposable) assert.equal(await exists(folder, top(path)), false, path);
    for (const path of root) assert.equal(await read(folder, path), `original ${path}`, path);
    assert.equal(await exists(folder, 'userdata/.legacy-profile-pending'), false);
    assert.equal(await read(folder, 'userdata/settings.json'), 'changed by the reader');
    // Later calls and boots change nothing.
    const after = await readdir(join(folder, kept), { recursive: true });
    assert.equal(run('finish-migration', folder), '');
    assert.equal(run('start', folder), 'current');
    assert.deepEqual(await readdir(join(folder, kept), { recursive: true }), after);
});

await check('a failed copy leaves no profile and the next start repeats it', async () => {
    const folder = await device(Object.keys(profile));
    await chmod(join(folder, 'kosync.json'), 0o000);
    fails('start', folder);
    assert.equal(await exists(folder, 'userdata'), false);
    // The partial copy would keep the space that a full drive needs.
    assert.equal(await exists(folder, 'releases/.legacy-profile'), false);
    assert.equal(await read(folder, 'reader-settings.json'), 'original reader-settings.json');
    await chmod(join(folder, 'kosync.json'), 0o600);
    assert.equal(run('start', folder), 'current');
    assert.equal(await read(folder, 'userdata/kosync.json'), 'original kosync.json');
    assert.equal(await exists(folder, 'releases/.legacy-profile'), false);
});

await check('a link in the profile stops the copy, an unknown link is ignored', async () => {
    const folder = await device(['reader-settings.json']);
    await symlink('missing-target', join(folder, 'custom-pins'));
    await symlink('missing-target', join(folder, 'unknown-link'));
    fails('start', folder);
    assert.equal(await exists(folder, 'userdata'), false);
    await rm(join(folder, 'custom-pins'));
    assert.equal(run('start', folder), 'current');
    assert.equal(await exists(folder, 'userdata/unknown-link'), false);
    assert.equal(run('finish-migration', folder), '');
    assert.equal(await exists(folder, 'unknown-link'), true);
});

await check('a fresh install has nothing to clean up', async () => {
    const folder = await device(root);
    assert.equal(run('start', folder), 'current');
    assert.deepEqual(await readdir(join(folder, 'userdata')), []);
    assert.equal(run('finish-migration', folder), '');
    assert.deepEqual(await readdir(join(folder, 'userdata')), []);
    for (const path of root) assert.equal(await read(folder, path), `original ${path}`, path);
});

await check('an existing profile is never replaced or cleaned up', async () => {
    const folder = await device(['reader-settings.json', 'kobalt.sqlite']);
    await put(folder, 'userdata/settings.json', 'current profile');
    assert.equal(run('start', folder), 'current');
    assert.equal(run('finish-migration', folder), '');
    assert.equal(await read(folder, 'userdata/settings.json'), 'current profile');
    assert.equal(await read(folder, 'reader-settings.json'), 'original reader-settings.json');
    assert.equal(await exists(folder, 'userdata/backups'), false);
});

await check('only caches left: they are deleted without a backup folder', async () => {
    const folder = await device(disposable);
    assert.equal(run('start', folder), 'current');
    assert.equal(await exists(folder, 'userdata/.legacy-profile-pending'), true);
    assert.equal(run('finish-migration', folder), '');
    for (const path of disposable) assert.equal(await exists(folder, top(path)), false, path);
    assert.equal(await exists(folder, 'userdata/backups'), false);
});

await check('an interrupted cleanup finishes without duplicates', async () => {
    const folder = await device(['reader-settings.json', 'kobalt.sqlite', '.reading-history.lock']);
    assert.equal(run('start', folder), 'current');
    // The first call moved the settings, then the device lost power.
    await mkdir(join(folder, kept), { recursive: true });
    await rename(join(folder, 'reader-settings.json'), join(folder, kept + 'reader-settings.json'));
    assert.equal(run('finish-migration', folder), '');
    assert.deepEqual((await readdir(join(folder, kept))).sort(), ['kobalt.sqlite', 'reader-settings.json']);
    assert.equal(await exists(folder, '.reading-history.lock'), false);
    assert.equal(await exists(folder, 'userdata/.legacy-profile-pending'), false);
});

await check('a kept file is never replaced', async () => {
    const folder = await device(['last-boot.json']);
    assert.equal(run('start', folder), 'current');
    await put(folder, kept + 'last-boot.json', 'restored by the user');
    await put(folder, kept + 'last-boot.json.2', 'an older copy');
    assert.equal(run('finish-migration', folder), '');
    assert.equal(await read(folder, kept + 'last-boot.json'), 'restored by the user');
    assert.equal(await read(folder, kept + 'last-boot.json.2'), 'an older copy');
    assert.equal(await read(folder, kept + 'last-boot.json.3'), 'original last-boot.json');
});

await check('a blocked backup folder changes nothing and keeps the cleanup pending', async () => {
    const folder = await device(['reader-settings.json', '.reading-history.lock']);
    assert.equal(run('start', folder), 'current');
    await put(folder, 'userdata/backups', 'a file where the folder belongs');
    fails('finish-migration', folder);
    assert.equal(await read(folder, 'reader-settings.json'), 'original reader-settings.json');
    assert.equal(await exists(folder, '.reading-history.lock'), true);
    assert.equal(await exists(folder, 'userdata/.legacy-profile-pending'), true);
    await rm(join(folder, 'userdata/backups'));
    assert.equal(run('finish-migration', folder), '');
    assert.equal(await read(folder, kept + 'reader-settings.json'), 'original reader-settings.json');
    assert.equal(await exists(folder, '.reading-history.lock'), false);
});

await check('the migrated database opens with its data', async () => {
    const folder = await device([]);
    const database = join(folder, 'kobalt.sqlite');
    execFileSync('sqlite3', [database, 'PRAGMA application_id=1262571057; CREATE TABLE progress(page INTEGER); INSERT INTO progress VALUES (42)']);
    assert.equal(run('start', folder), 'current');
    const sql = (path, statement) => execFileSync('sqlite3', [join(folder, path), statement], { encoding: 'utf8' }).trim();
    assert.equal(sql('userdata/kobalt.sqlite', 'SELECT page FROM progress'), '42');
    assert.equal(sql('userdata/kobalt.sqlite', 'PRAGMA integrity_check'), 'ok');
    assert.equal(run('finish-migration', folder), '');
    assert.equal(sql(kept + 'kobalt.sqlite', 'SELECT page FROM progress'), '42');
});

// Profiles that released betas wrote on a Kobo (tests/fixtures/profiles). The
// migration must copy every profile file unchanged and leave every other root
// entry where it is.
const fixtures = join(dirname(new URL(import.meta.url).pathname), '../../fixtures/profiles');
const profileEntry = name => Object.keys(profile).some(path => top(path) === name) || /^[0-9a-f]{64}\.json$/.test(name);
const disposableEntry = name => disposable.some(path => top(path) === name);
for (const release of (await readdir(fixtures)).filter(name => name.startsWith('v')).sort()) {
    await check(`the ${release} profile migrates unchanged`, async () => {
        const folder = await device([]);
        const files = (await readdir(join(fixtures, release), { recursive: true, withFileTypes: true }))
            .filter(entry => entry.isFile())
            .map(entry => join(entry.parentPath, entry.name).slice(join(fixtures, release).length + 1));
        assert.ok(files.length > 0);
        for (const path of files) await put(folder, path, await readFile(join(fixtures, release, path)));
        const original = path => readFile(join(fixtures, release, path));
        const renamed = path => (path === 'reader-settings.json' ? 'settings.json' : path);
        assert.equal(run('start', folder), 'current');
        for (const path of files) {
            const copied = await exists(folder, 'userdata/' + renamed(path));
            assert.equal(copied, profileEntry(top(path)), `${path} copied: ${copied}`);
            if (copied) assert.deepEqual(await readFile(join(folder, 'userdata', renamed(path))), await original(path), path);
        }
        assert.equal(run('finish-migration', folder), '');
        for (const path of files) {
            if (profileEntry(top(path))) {
                assert.deepEqual(await readFile(join(folder, kept, path)), await original(path), path);
                assert.equal(await exists(folder, top(path)), false, path);
            } else if (disposableEntry(top(path))) {
                assert.equal(await exists(folder, top(path)), false, path);
            } else {
                assert.deepEqual(await readFile(join(folder, path)), await original(path), path);
            }
        }
    });
}
