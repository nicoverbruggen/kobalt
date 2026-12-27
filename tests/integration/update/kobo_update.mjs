// The mock release feed never leave loopback.
import assert from 'node:assert/strict';
import { execFile } from 'node:child_process';
import { createHash } from 'node:crypto';
import { mkdir, mkdtemp, readFile, readdir, rm, writeFile } from 'node:fs/promises';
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
// Send a package in this many pieces, and stop after `pausedAfter` of them.
let pieces = 0;
let pausedAfter = Infinity;
let redirectTrial = false;
const server = createServer((req, res) => {
    if (stall) return;
    assert.equal(req.headers['x-kobalt-emergency'],
                 /^\/ota\/(stable|beta)\/qt[56]$/.test(req.url) ? '1' : undefined);
    if (redirectTrial && req.url === '/ota/trial/example/trial/qt6') {
        res.writeHead(302, { Location: 'http://127.0.0.1:1/ota/trial/other/trial/qt6' });
        return res.end();
    }
    if (req.url === '/ota/trial/example/trial/qt6')
        return res.end(JSON.stringify(noUpdates ? {source: 'none'} : nightly));
    if (/^\/ota\/(stable|beta|nightly)\/qt[56]$/.test(req.url)) {
        const policy = req.url.includes('/nightly/') ? nightly : github;
        return res.end(JSON.stringify(noUpdates ? {source: 'none'} : policy));
    }
    if (req.url.startsWith('/releases?per_page=30&page=')) {
        const offset = (Number(new URL(req.url, 'http://localhost').searchParams.get('page')) - 1) * 30;
        releaseChecks++;
        return res.end(JSON.stringify(entries.slice(offset, offset + 30)));
    }
    payloadRequests++;
    const bytes = files.get(req.url);
    if (!bytes) res.writeHead(404);
    if (!bytes || !pieces) return res.end(bytes);
    res.writeHead(200, { 'Content-Length': bytes.length });
    const size = Math.ceil(bytes.length / pieces);
    let sent = 0;
    const timer = setInterval(() => {
        if (sent >= pausedAfter) return;
        res.write(bytes.subarray(sent * size, (sent + 1) * size));
        if (++sent < pieces) return;
        clearInterval(timer);
        res.end();
    }, 200);
    res.on('close', () => clearInterval(timer));
});
try {
    await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
    const assets = [];
    for (const lane of [5, 6]) {
        const name = `Kobalt-qt${lane}.zip`;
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
               { ...release, tag_name: 'v1.0-beta.20', assets: [{ name: 'Kobalt-qt5.zip' }] }];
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
    assert.equal(await check(6), tag + ' Kobalt-qt6.zip');
    assert.equal(releaseChecks, 0);
    github = {source: 'github'};
    for (const lane of [5, 6])
        assert.equal(await check(lane), tag + ' Kobalt-qt' + lane + '.zip');
    assert.equal(await check(6, 'v1.0-beta.9', ['--check-stable']), 'current');
    // Use the full transaction, including the final check after the restart notice.
    for (const [fault, expected] of [
        ['replaced', 'storage'], ['rename', 'storage'], ['corrupt', 'storage'],
        ['read-only', 'storage'], ['sync', 'storage'], ['full', 'space'], ['small', 'space'],
        ['expand', 'space'], ['backup', 'storage'], ['usb', 'recovery'], ['late-sync', 'recovery'],
        ['restart-usb', 'withheld'], ['restart-sync', 'withheld'], ['retry', 'restart'],
        ['interrupted', 'restart'], ['healthy', 'restart'],
    ]) {
        const root = await mkdtemp(join(dir, 'install-'));
        const releases = join(root, 'releases');
        const current = join(releases, 'current');
        await mkdir(join(current, 'package'), {recursive: true});
        await writeFile(join(current, 'version'), 'v1.0-beta.9');
        await mkdir(join(root, 'userdata'));
        const provider = join(root, 'providers/example');
        await mkdir(provider, {recursive: true});
        await writeFile(join(provider, 'qt6.so'), 'user module');
        if (fault === 'retry') {
            for (const name of ['incoming', '.preparing']) {
                await mkdir(join(releases, name));
                await writeFile(join(releases, name, 'stale'), 'partial backup or package');
            }
        }
        const profile = 'x'.repeat(8192);
        await writeFile(join(root, 'userdata/settings.json'), profile);
        if (fault === 'interrupted') {
            await assert.rejects(run(probe, ['install', root, 'interrupt-unpack'], {
                env: {...process.env, KOBALT_TEST_PORT: String(server.address().port)},
            }), {code: 42});
            assert.equal(await readFile(join(current, 'version'), 'utf8'), 'v1.0-beta.9');
            assert.equal(await readFile(join(root, 'userdata/settings.json'), 'utf8'), profile);
        }
        const before = payloadRequests;
        const {stdout} = await run(probe, ['install', root, fault], {
            env: {...process.env, KOBALT_TEST_PORT: String(server.address().port)},
        });
        assert.equal(stdout.trim(), expected, fault);
        assert.equal(await readFile(join(provider, 'qt6.so'), 'utf8'), 'user module', fault);
        const early = ['replaced', 'rename', 'corrupt', 'read-only', 'sync', 'full', 'small'].includes(fault);
        assert.equal(payloadRequests - before, early ? 0 : 1, fault);
        const paths = await readdir(releases);
        assert.ok(!paths.some(path => /^\.(check|archive|download)-/.test(path)), fault);
        assert.equal(await readFile(join(root, 'userdata/settings.json'), 'utf8'), profile);
        const published = expected === 'restart' || expected === 'withheld';
        assert.equal(paths.includes('.trial'), published || expected === 'recovery', fault);
        if (published) {
            assert.ok(!paths.includes('.preparing'), fault);
            assert.equal(await readFile(join(current, 'version'), 'utf8'), tag);
            assert.equal(await readFile(join(releases, 'rollback/userdata_backup/settings.json'), 'utf8'), profile);
        }
        const old = fault === 'replaced' ? join(root, 'detached/current')
            : paths.includes('rollback') ? join(releases, 'rollback') : current;
        assert.equal(await readFile(join(old, 'version'), 'utf8'), 'v1.0-beta.9');
    }
    const originalEntries = entries;
    entries = ['nightly', 'trial', 'debug'].map(stage => ({
        ...release, tag_name: 'v1.0-' + stage + '.400',
        assets: assets.map(asset => ({ ...asset, label: 'Build 400' }))
    }));
    assert.equal(await check(6, tag, [], 300), 'current');
    entries = originalEntries;
    const installedNightly = 'v1.0-nightly.300';
    const older = { ...release, assets: assets.map(asset => ({ ...asset, label: 'Build 299' })) };
    const legacy = { ...release, tag_name: 'v1.0-beta.5' };
    for (const asset of assets)
        files.set('/download/' + legacy.tag_name + '/' + asset.name,
                  files.get('/download/' + tag + '/' + asset.name));
    for (const [first, last] of [[legacy, older], [older, legacy]]) {
        entries = [first, ...Array(29).fill({ draft: true }), last];
        for (const lane of [5, 6]) {
            assert.equal(await check(lane, installedNightly, [], 300), legacy.tag_name + ' Kobalt-qt' + lane + '.zip');
            // Both are eligible against build 298. The higher tag wins in either order.
            assert.equal(await check(lane, installedNightly, [], 298), tag + ' Kobalt-qt' + lane + '.zip');
        }
    }
    // Rebuilding an older tag can put tag order and build order at odds.
    const rebuilt = { ...legacy, assets: assets.map(asset => ({ ...asset, label: 'Build 301' })) };
    const numbered = { ...older, tag_name: 'v1.0-RC.1' };
    // Promoting a candidate changes its tag, but installed RCs need a newer build.
    const final = { ...numbered, tag_name: 'v1.0', prerelease: false };
    for (const asset of assets) {
        const zip = files.get('/download/' + tag + '/' + asset.name);
        for (const entry of [numbered, final])
            files.set('/download/' + entry.tag_name + '/' + asset.name, zip);
    }
    for (const lane of [5, 6]) {
        entries = [numbered];
        assert.equal(await check(lane, 'v1.0-beta.12', ['--check-stable'], 298), 'current');
        for (const flags of [[], ['--nightly']])
            assert.equal(await check(lane, 'v1.0-beta.12', flags, 298), numbered.tag_name + ' Kobalt-qt' + lane + '.zip');
        entries = [final];
        for (const flags of [[], ['--nightly'], ['--check-stable']])
            assert.equal(await check(lane, numbered.tag_name, flags, 299), 'current');
        entries = [{ ...final, assets: assets.map(asset => ({ ...asset, label: 'Build 300' })) }];
        assert.equal(await check(lane, numbered.tag_name, ['--check-stable'], 299), final.tag_name);
        for (const flags of [[], ['--nightly']])
            assert.equal(await check(lane, numbered.tag_name, flags, 299), final.tag_name + ' Kobalt-qt' + lane + '.zip');
    }
    const mixed = [numbered, rebuilt, release];
    for (const first of mixed) {
        const [second, third] = mixed.filter(item => item !== first);
        for (const [middle, last] of [[second, third], [third, second]]) {
            entries = [first, ...Array(28).fill({ draft: true }), middle, last];
            for (const lane of [5, 6])
                assert.equal(await check(lane, installedNightly, [], 298), tag + ' Kobalt-qt' + lane + '.zip');
        }
    }
    entries = originalEntries;
    entries.push({ ...release, tag_name: 'v1.0', prerelease: false });
    assert.equal(await check(6, 'v1.0-beta.9', ['--check-stable']), 'v1.0');
    entries.pop();
    assert.equal(await check(6, 'v1.0-beta.9', ['--nightly']), tag + ' Kobalt-qt6.zip');
    const nightlyPath = '/test-builds/' + 'a'.repeat(48) + '/manual.zip';
    files.set(nightlyPath, files.get('/download/' + tag + '/Kobalt-qt6.zip'));
    nightly = { source: 'upload', target: 'qt6', tag, size: assets[1].size, sha256: assets[1].digest.slice(7), path: nightlyPath };
    // A GitHub outage must not change the release channel or skip verification.
    const checksBeforePin = releaseChecks;
    for (const lane of [5, 6]) {
        const path = '/test-builds/' + 'b'.repeat(48) + '/release.zip';
        const asset = assets[lane - 5];
        files.set(path, files.get('/download/' + tag + '/' + asset.name));
        github = { source: 'upload', target: 'qt' + lane, tag, size: asset.size,
                   sha256: asset.digest.slice(7), path, buildNumber: 301 };
        await assert.rejects(check(lane), /Invalid update channel/);
        github.emergencyChannel = 'beta';
        assert.equal(await check(lane, tag, [], 300), tag + ' ' + asset.name);
        assert.equal(await check(lane, tag, [], 301), 'current');
        await assert.rejects(check(lane, tag, ['--check-stable']), /Invalid emergency/);
        for (const bad of ['v1.0', 'v1.0-nightly.301', 'v1.0-RC.1', 'v1.0-debug.1', 'v1.0-trial.1']) {
            github.tag = bad;
            await assert.rejects(check(lane, tag, [], 300), /Invalid update release/);
        }
        github.emergencyChannel = 'stable';
        for (const bad of [tag, 'v1.0-nightly.301']) {
            github.tag = bad;
            await assert.rejects(check(lane, tag, ['--check-stable'], 300), /Invalid update release/);
        }
        github.tag = 'v1.0';
        assert.equal(await check(lane, tag, ['--check-stable'], 300), 'v1.0');
        delete github.buildNumber;
        await assert.rejects(check(lane, tag, ['--check-stable'], 300), /Invalid update release/);
        github = { ...github, source: 'github', tag: 'v1.0-nightly.301', buildNumber: 301 };
        delete github.emergencyChannel;
        await assert.rejects(check(lane, tag, [], 300), /Invalid update release/);
    }
    // A renamed nightly with a correct outer digest must still fail at staging.
    const manifestFile = join(dir, '.adds/kobalt/releases/current/manifest.json');
    const emergencyOriginal = await readFile(manifestFile);
    const emergencyZip = join(dir, 'emergency.zip');
    for (const internalTag of ['v1.0-nightly.301', tag]) {
        await writeFile(manifestFile, JSON.stringify({ ...JSON.parse(emergencyOriginal), tag: internalTag, buildNumber: 301 }));
        await run('cmake', ['-E', 'tar', 'cf', emergencyZip, '--format=zip', '.adds'], { cwd: dir });
        const bytes = await readFile(emergencyZip);
        const path = '/test-builds/' + 'c'.repeat(48) + '/emergency.zip';
        files.set(path, bytes);
        github = { source: 'upload', emergencyChannel: 'beta', target: 'qt6', tag, buildNumber: 301,
                   path, size: bytes.length, sha256: hash(bytes) };
        const staging = await mkdtemp(join(dir, 'emergency-'));
        const install = check(6, tag, [staging], 300);
        if (internalTag !== tag) await assert.rejects(install);
        else assert.equal(await install, tag + ' Kobalt-qt6.zip');
    }
    await writeFile(manifestFile, emergencyOriginal);
    assert.equal(releaseChecks, checksBeforePin);
    github = {source: 'github'};
    assert.equal(await check(6, 'v1.0-beta.9', ['--nightly']), tag + ' Kobalt-qt6.zip');
    assert.equal(await check(6, tag, ['--nightly']), 'current');
    assert.equal(await check(6, 'v1.0', ['--nightly']), 'current');
    redirectTrial = true;
    await assert.rejects(check(6, tag, ['--trial']), /Insecure update redirect/);
    redirectTrial = false;
    await assert.rejects(check(6, tag, ['--trial']), /Invalid update release details/);
    nightly.buildNumber = 100093;
    assert.equal(await check(6, tag, ['--trial'], 100092), tag + ' Kobalt-qt6.zip');
    assert.equal(await check(6, tag, ['--trial'], 100093), 'current');
    noUpdates = true;
    assert.equal(await check(6, tag, ['--trial'], 100092), 'current');
    noUpdates = false;
    assert.equal(await check(6, tag, ['--nightly'], 100092), tag + ' Kobalt-qt6.zip');
    assert.equal(await check(6, tag, ['--nightly'], 100093), 'current');
    assert.equal(await check(6, tag, ['--nightly'], 100094), 'current');
    nightly.buildNumber = -1;
    await assert.rejects(check(6, tag, ['--nightly']), /Invalid update release details/);
    delete nightly.buildNumber;
    assert.equal(releaseChecks, checksBeforePin);
    nightly.tag = 'v1.0-nightly.1522';
    nightly.buildNumber = 1522;
    assert.equal(await check(6, 'v1.0-beta.11', ['--nightly'], 1366), nightly.tag + ' Kobalt-qt6.zip');
    assert.equal(await check(6, 'v1.0-beta.11', ['--nightly'], 1522), 'current');
    assert.equal(await check(6, 'v1.0-beta.11', ['--nightly']), 'current');
    delete nightly.buildNumber;
    nightly.tag = 'v1.1-nightly.10';
    assert.equal(await check(6, 'v1.1-nightly.9', ['--nightly']), nightly.tag + ' Kobalt-qt6.zip');
    assert.equal(await check(6, 'v1.1-beta.1', ['--nightly']), 'current');
    nightly.path = 'https://other.example/nightly.zip';
    await assert.rejects(check(6, tag, ['--nightly']), /Invalid update download/);
    nightly = {source: 'github'};
    await assert.rejects(check(6, tag, ['--trial']), /Invalid trial update source/);
    const releases = await mkdtemp(join(dir, 'releases-'));
    assert.equal(await check(6, 'v1.0-beta.9', [releases]), tag + ' Kobalt-qt6.zip');
    assert.equal(await readFile(join(releases, 'incoming/version'), 'utf8'), tag);
    assert.equal(await readFile(join(releases, 'incoming/package/libraries/kobalt.so'), 'utf8'), 'firmware lane 6');
    const installed = join(releases, 'incoming');
    const image = () => run(probe, ['image', '6', installed], { env: { ...process.env, TMPDIR: dir } });
    assert.equal((await image()).stdout.trim(), String(Buffer.byteLength('firmware lane 6')));
    await writeFile(join(installed, 'package/libraries/kobalt.so'), 'changed on SD');
    await assert.rejects(image(), /Invalid installed/);
    // A slow download continues while data arrives. Only silence ends it.
    process.env.KOBALT_TEST_SILENCE_LIMIT = '1500';
    pieces = 15;
    assert.equal(await check(6), tag + ' Kobalt-qt6.zip');
    pausedAfter = 3;
    await assert.rejects(check(6), /retry download: Update transfer timed out/);
    pieces = 0;
    delete process.env.KOBALT_TEST_SILENCE_LIMIT;
    stall = true;
    await assert.rejects(check(5, 'v1.0-beta.9', ['--revoke-storage']), /storage is no longer available/);
    stall = false;
    assert.equal(await check(5, tag), 'current');
    assert.equal(await check(5, 'v1.0'), 'current');
    const base = '/download/' + tag + '/Kobalt-qt';
    const wrongLane = await mkdtemp(join(dir, 'wrong-target-'));
    await assert.rejects(check(5, 'v1.0-beta.9', [wrongLane]));
    // Exercise the inner manifest even when the outer ZIP digest is correct.
    const pkg = join(dir, '.adds/kobalt/releases/current');
    const manifestPath = join(pkg, 'manifest.json');
    const original = JSON.parse(await readFile(manifestPath, 'utf8'));
    const stageArchive = async (build = 0, eligible = false) => {
        const name = 'Kobalt-qt6.zip';
        const path = join(dir, name);
        await run('cmake', ['-E', 'tar', 'cf', path, '--format=zip', '.adds'], { cwd: dir });
        const data = await readFile(path);
        files.set(base + '6.zip', data);
        entries = [{ ...release, assets: [{ name, size: data.length, digest: 'sha256:' + hash(data) }] }];
        const stage = await mkdtemp(join(dir, 'stage-'));
        const result = check(6, 'v1.0-beta.9', [stage], build);
        if (eligible) {
            assert.equal(await result, tag + ' ' + name);
            assert.equal(await readFile(join(stage, 'incoming/version'), 'utf8'), tag);
            return;
        }
        await assert.rejects(result, /Could not stage/);
        await assert.rejects(readFile(join(stage, 'incoming/version')), { code: 'ENOENT' });
    };
    const invalid = () => stageArchive();
    for (const buildNumber of [299, 300, 301]) {
        await writeFile(manifestPath, JSON.stringify({ ...original, buildNumber }));
        await stageArchive(300, buildNumber > 300);
    }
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
    assert.equal(await check(5), tag + ' Kobalt-qt5.zip');
    const damaged = Buffer.from(payload);
    damaged[0] ^= 1;
    files.set(base + '5.zip', damaged);
    await assert.rejects(check(5), /failed: ZIP does not match/);
    entries = [{ ...release, assets: [{ name: 'Kobalt-qt5.zip' }] }];
    assert.equal(await check(5), 'current');
} finally {
    server.closeAllConnections();
    await new Promise(resolve => server.close(resolve));
    await rm(dir, { recursive: true, force: true });
}
