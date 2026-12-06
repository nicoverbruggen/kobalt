// The mock release feed never leave loopback.
import assert from 'node:assert/strict';
import { execFile } from 'node:child_process';
import { createHash } from 'node:crypto';
import { mkdir, mkdtemp, readFile, rm, writeFile } from 'node:fs/promises';
import { createServer } from 'node:http';
import { join } from 'node:path';
import { promisify } from 'node:util';

const run = promisify(execFile);
const [probe, build] = process.argv.slice(2);
const dir = await mkdtemp(join(build, 'ota-fixture-'));
const hash = data => createHash('sha256').update(data).digest('hex');
const tag = 'v1.0-beta.11';
const files = new Map();
let entries;
let nightly = { source: 'github' };
let releaseChecks = 0;
let noUpdates = false;
let github = {source: 'github'};
let payloadRequests = 0;
let stall = false;
const server = createServer((req, res) => {
    if (stall) return;
    if (/^\/ota\/(stable|beta|nightly)\/qt[56]$/.test(req.url)) {
        const policy = req.url.includes('/nightly/') ? nightly : github;
        return res.end(JSON.stringify(noUpdates ? {source: 'none'} : policy));
    }
    if (req.url === '/releases?per_page=30&page=1') {
        releaseChecks++;
        return res.end(JSON.stringify(entries));
    }
    payloadRequests++;
    const bytes = files.get(req.url);
    if (!bytes) res.writeHead(404);
    res.end(bytes);
});
try {
    await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
    const assets = [];
    for (const lane of [5, 6]) {
        const name = `Kobalt-nickel-qt${lane}.zip`;
        const path = join(dir, name);
        const pkg = join(dir, '.adds/kobalt/releases/current/package');
        await mkdir(join(pkg, 'assets'), { recursive: true });
        await mkdir(join(pkg, 'libraries'), { recursive: true });
        await writeFile(join(pkg, '../version'), tag);
        await writeFile(join(pkg, 'assets/manifest.json'), '{}');
        const binary = 'firmware lane ' + lane;
        await writeFile(join(pkg, 'libraries/kobalt.so'), binary);
        const manifest = { format: 1, product: 'kobalt-kobo', tag, target: 'qt' + lane,
            files: { 'libraries/kobalt.so': { size: binary.length, sha256: hash(binary) },
                     'assets/manifest.json': { size: 2, sha256: hash('{}') } } };
        await writeFile(join(pkg, '../manifest.json'), JSON.stringify(manifest));
        await run('cmake', ['-E', 'tar', 'cf', path, '--format=zip', '.adds'], { cwd: dir });
        const data = await readFile(path);
        assets.push({ name, size: data.length, digest: 'sha256:' + hash(data) });
        files.set('/download/' + tag + '/' + name, data);
    }
    const release = { tag_name: tag, draft: false, prerelease: true, assets };
    entries = [{ ...release, tag_name: 'v1.0', draft: true }, release,
               { ...release, tag_name: 'v1.0-beta.20', assets: [{ name: 'Kobalt-nickel-qt5.zip' }] }];
    const check = async (lane, version = 'v1.0-beta.9', destination = [], installedBuild = 0) =>
        (await run(probe, [String(server.address().port), String(lane), version, ...destination],
                   { env: { ...process.env, TMPDIR: dir, KOBALT_TEST_INSTALLED_BUILD: String(installedBuild) } })).stdout.trim();
    noUpdates = true;
    for (const lane of [5, 6])
        for (const flags of [[], ['--check-stable'], ['--nightly']])
            assert.equal(await check(lane, 'v1.0-beta.9', flags), 'current');
    assert.equal(releaseChecks, 0);
    assert.equal(payloadRequests, 0);
    noUpdates = false;
    github = {source: 'github', tag, target: 'qt6', size: assets[1].size, sha256: assets[1].digest.slice(7)};
    assert.equal(await check(6), tag + ' Kobalt-nickel-qt6.zip');
    assert.equal(releaseChecks, 0);
    const currentPath = '/download/' + tag + '/' + assets[1].name;
    const legacy = { ...assets[1], name: 'Kobalt-qt6.zip' };
    const legacyPath = '/download/' + tag + '/' + legacy.name;
    files.set(legacyPath, files.get(currentPath));
    files.delete(currentPath);
    assert.equal(await check(6), tag + ' Kobalt-nickel-qt6.zip');
    github = {source: 'github'};
    entries = [{ ...release, assets: [legacy] }];
    assert.equal(await check(6), tag + ' Kobalt-qt6.zip');
    files.set(currentPath, files.get(legacyPath));
    files.delete(legacyPath);
    entries = [release];
    for (const lane of [5, 6])
        assert.equal(await check(lane), tag + ' Kobalt-nickel-qt' + lane + '.zip');
    assert.equal(await check(6, 'v1.0-beta.9', ['--check-stable']), 'current');
    entries.push({ ...release, tag_name: 'v1.0', prerelease: false });
    assert.equal(await check(6, 'v1.0-beta.9', ['--check-stable']), 'v1.0');
    entries.pop();
    assert.equal(await check(6, 'v1.0-beta.9', ['--nightly']), tag + ' Kobalt-nickel-qt6.zip');
    const nightlyPath = '/test-builds/' + 'a'.repeat(48) + '/manual.zip';
    files.set(nightlyPath, files.get('/download/' + tag + '/Kobalt-nickel-qt6.zip'));
    nightly = { source: 'upload', target: 'qt6', tag, size: assets[1].size, sha256: assets[1].digest.slice(7), path: nightlyPath };
    const checksBeforePin = releaseChecks;
    assert.equal(await check(6, 'v1.0-beta.9', ['--nightly']), tag + ' Kobalt-nickel-qt6.zip');
    assert.equal(await check(6, tag, ['--nightly']), 'current');
    assert.equal(await check(6, 'v1.0', ['--nightly']), 'current');
    nightly.buildNumber = 100093;
    assert.equal(await check(6, tag, ['--nightly'], 100092), tag + ' Kobalt-nickel-qt6.zip');
    assert.equal(await check(6, tag, ['--nightly'], 100093), 'current');
    assert.equal(await check(6, tag, ['--nightly'], 100094), 'current');
    nightly.buildNumber = -1;
    await assert.rejects(check(6, tag, ['--nightly']), /Invalid update release details/);
    delete nightly.buildNumber;
    assert.equal(releaseChecks, checksBeforePin);
    nightly.tag = 'v1.0-nightly.1522';
    nightly.buildNumber = 1522;
    assert.equal(await check(6, 'v1.0-beta.11', ['--nightly'], 1366), nightly.tag + ' Kobalt-nickel-qt6.zip');
    assert.equal(await check(6, 'v1.0-beta.11', ['--nightly'], 1522), 'current');
    assert.equal(await check(6, 'v1.0-beta.11', ['--nightly']), 'current');
    delete nightly.buildNumber;
    nightly.tag = 'v1.1-nightly.10';
    assert.equal(await check(6, 'v1.1-nightly.9', ['--nightly']), nightly.tag + ' Kobalt-nickel-qt6.zip');
    assert.equal(await check(6, 'v1.1-beta.1', ['--nightly']), 'current');
    nightly.path = 'https://other.example/nightly.zip';
    await assert.rejects(check(6, tag, ['--nightly']), /Invalid nightly/);
    nightly = {source: 'github'};
    const releases = await mkdtemp(join(dir, 'releases-'));
    assert.equal(await check(6, 'v1.0-beta.9', [releases]), tag + ' Kobalt-nickel-qt6.zip');
    assert.equal(await readFile(join(releases, 'incoming/version'), 'utf8'), tag);
    assert.equal(await readFile(join(releases, 'incoming/package/libraries/kobalt.so'), 'utf8'), 'firmware lane 6');
    const installed = join(releases, 'incoming');
    const image = () => run(probe, ['image', '6', installed], { env: { ...process.env, TMPDIR: dir } });
    assert.equal((await image()).stdout.trim(), String(Buffer.byteLength('firmware lane 6')));
    await writeFile(join(installed, 'package/libraries/kobalt.so'), 'changed on SD');
    await assert.rejects(image(), /Invalid installed/);
    stall = true;
    await assert.rejects(check(5, 'v1.0-beta.9', ['--revoke-storage']), /storage is no longer available/);
    stall = false;
    assert.equal(await check(5, tag), 'current');
    assert.equal(await check(5, 'v1.0'), 'current');
    const base = '/download/' + tag + '/Kobalt-nickel-qt';
    const wrongLane = await mkdtemp(join(dir, 'wrong-target-'));
    await assert.rejects(check(5, 'v1.0-beta.9', [wrongLane]));
    // Exercise the inner manifest even when the outer ZIP digest is correct.
    const pkg = join(dir, '.adds/kobalt/releases/current');
    const manifestPath = join(pkg, 'manifest.json');
    const original = JSON.parse(await readFile(manifestPath, 'utf8'));
    const invalid = async () => {
        const name = 'Kobalt-nickel-qt6.zip';
        const path = join(dir, name);
        await run('cmake', ['-E', 'tar', 'cf', path, '--format=zip', '.adds'], { cwd: dir });
        const data = await readFile(path);
        files.set(base + '6.zip', data);
        entries = [{ ...release, assets: [{ name, size: data.length, digest: 'sha256:' + hash(data) }] }];
        const stage = await mkdtemp(join(dir, 'invalid-'));
        await assert.rejects(check(6, 'v1.0-beta.9', [stage]), /Could not stage/);
        await assert.rejects(readFile(join(stage, 'incoming/version')), { code: 'ENOENT' });
    };
    await rm(manifestPath);
    await invalid();
    await writeFile(manifestPath, JSON.stringify({ ...original, tag: 'v1.0-beta.99' }));
    await invalid();
    await writeFile(manifestPath, JSON.stringify(original));
    await writeFile(join(pkg, 'package/assets/extra'), 'unlisted');
    await invalid();
    await rm(join(pkg, 'package/assets/extra'));
    await writeFile(join(pkg, 'package/libraries/kobalt.so'), 'firmware lane X');
    await invalid();
    entries = [release];
    const payload = files.get(base + '5.zip');
    files.delete(base + '5.zip');
    await assert.rejects(check(5), /retry download:/);
    files.set(base + '5.zip', payload);
    assert.equal(await check(5), tag + ' Kobalt-nickel-qt5.zip');
    const damaged = Buffer.from(payload);
    damaged[0] ^= 1;
    files.set(base + '5.zip', damaged);
    await assert.rejects(check(5), /failed: ZIP does not match/);
    entries = [{ ...release, assets: [{ name: 'Kobalt-nickel-qt5.zip' }] }];
    assert.equal(await check(5), 'current');
} finally {
    server.closeAllConnections();
    await new Promise(resolve => server.close(resolve));
    await rm(dir, { recursive: true, force: true });
}
