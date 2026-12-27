import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { once } from 'node:events';
import { existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { get } from 'node:https';
import { dirname, join, resolve } from 'node:path';
import test from 'node:test';
import { fileURLToPath } from 'node:url';
import { feedUrl, init, trialServer } from './reader-trial.mjs';

const ip = '127.0.0.1';
const sha = bytes => createHash('sha256').update(bytes).digest('hex');
const cli = fileURLToPath(new URL('reader-trial.mjs', import.meta.url));

function fixture(root, target, buildNumber, options = {}) {
    const { address = ip, omit, badHash = false, ca = 'ca.pem', trial = true, restart = 1 } = options;
    const cwd = mkdtempSync(join(root, 'fixture-'));
    const kindle = target === 'kindle';
    const prefix = kindle ? 'kobalt/' : 'applications/kobalt/';
    const version = 'v1.1-nightly.' + buildNumber;
    const write = (name, data = 'file') => {
        if (name === omit) return;
        mkdirSync(dirname(join(cwd, name)), { recursive: true });
        writeFileSync(join(cwd, name), data);
    };
    write(prefix + 'assets/manifest.json', JSON.stringify({
        readerOta: target + '-v1', readerTrial: trial, version, buildNumber, pocketbookRestart: kindle ? undefined : restart
    }));
    const hashes = {};
    for (const abi of kindle ? ['kindle-softfp', 'kindle-armhf'] : ['', '-armhf']) {
        const path = name => prefix + (kindle ? 'runtime/' + abi + '/' + name : name.replace('/', abi + '/'));
        const binary = Buffer.concat([Buffer.from(feedUrl(address) + '\0', 'utf16le'), readFileSync(join(root, ca))]);
        hashes[abi] = badHash ? 'wrong' : sha(binary);
        write(path('bin/kobalt'), binary);
        for (const name of ['bin/qt.conf', 'lib/libQt6Core.so.6', 'plugins/platforms/libq' + target + '.so',
                           'plugins/sqldrivers/libqsqlite.so', 'plugins/tls/libqopensslbackend.so'])
            write(path(name));
        if (kindle)
            for (const name of ['device-info', 'power-bridge', 'repaint']) write(path('bin/kobalt-' + name));
    }
    if (kindle) {
        write('Kobalt-build.json', JSON.stringify({ target, readerTrial: trial, buildNumber, version, executable_sha256: hashes }));
        for (const name of ['kobalt/launcher/launch.sh', 'kobalt/launcher/runtime.sh', 'kobalt/launcher/supervisor.sh', 'documents/Kobalt.sh',
                           'extensions/kobalt/config.xml', 'extensions/kobalt/menu.json']) write(name);
    } else {
        write('applications/kobalt.app');
        write('system/bin/kobalt.app');
    }
    const zip = cwd + '.zip';
    execFileSync('cmake', ['-E', 'tar', 'cf', zip, '--format=zip',
                          ...(kindle ? ['kobalt', 'documents', 'extensions', 'Kobalt-build.json'] : ['applications', 'system'])], { cwd });
    return zip;
}

async function listen({ server, status }, ca, check) {
    server.listen(0, ip);
    await once(server, 'listening');
    status.listen(0, ip);
    await once(status, 'listening');
    const request = (path, options = {}) => new Promise((resolve, reject) => {
        get({ host: ip, port: server.address().port, ca, path, agent: false, ...options }, res => {
            const chunks = [];
            res.on('data', data => chunks.push(data));
            res.on('error', reject);
            res.on('end', () => resolve({ status: res.statusCode, headers: res.headers, body: Buffer.concat(chunks) }));
        }).on('error', reject);
    });
    try {
        await check(request, 'http://127.0.0.1:' + status.address().port);
    } finally {
        status.closeAllConnections();
        await new Promise(resolve => status.close(resolve));
        await new Promise(resolve => server.close(resolve));
    }
}

test('reader trial serves only validated updates over scoped HTTPS', async t => {
    const scratch = resolve(process.env.KOBALT_TEST_TMP_ROOT || 'build');
    mkdirSync(scratch, { recursive: true });
    const dir = mkdtempSync(join(scratch, 'reader-ota-'));
    t.after(() => rmSync(dir, { recursive: true, force: true }));
    const root = join(dir, 'trial');
    assert.match(execFileSync(process.execPath, [cli, '--help'], { encoding: 'utf8' }), /pair .*pocketbook/);
    for (const address of ['0.0.0.0', '10.0.0.256', '172.32.0.1', '::', 'example.com', '192.0.2.1'])
        assert.throws(() => feedUrl(address), /private IPv4/);
    init(ip, root);
    assert.equal(existsSync(join(root, 'ca.key')), false);
    assert.throws(() => init(ip, root), /EEXIST/);
    const ca = readFileSync(join(root, 'ca.pem'));
    const pb = fixture(root, 'pocketbook', 10);
    const pbNext = fixture(root, 'pocketbook', 11);
    const kindle = fixture(root, 'kindle', 10);
    const kindleNext = fixture(root, 'kindle', 12);
    execFileSync(process.execPath, [cli, 'verify', ip, root, kindle, kindleNext]);
    assert.throws(() => trialServer(ip, root, [pb, pbNext], 'invalid'), /Unknown trial fault/);
    assert.throws(() => trialServer('192.168.1.40', root, [pb, pbNext]), /certificate/);
    assert.throws(() => trialServer(ip, root, [pb, fixture(root, 'pocketbook', 11, { trial: false })]), /local trial/);
    assert.throws(() => trialServer(ip, root, [pb, fixture(root, 'pocketbook', 11, { restart: 0 })]), /support restart/);
    for (const pair of [[pb, pb], [pbNext, pb], [pb, kindleNext], [pb, pbNext, pb, pbNext]])
        assert.throws(() => trialServer(ip, root, pair), /increasing/);
    for (const opts of [{ address: '10.0.0.1' }, { ca: 'server.pem' }])
        assert.throws(() => trialServer(ip, root, [pb, fixture(root, 'pocketbook', 11, opts)]), /URL and CA/);
    const broken = fixture(root, 'kindle', 11, { omit: 'kobalt/runtime/kindle-softfp/bin/kobalt-repaint' });
    assert.throws(() => trialServer(ip, root, [kindle, broken]), /Missing .*kobalt-repaint/);
    assert.throws(() => trialServer(ip, root, [kindle, fixture(root, 'kindle', 11, { badHash: true })]), /checksum/);
    const expected = { pocketbook: readFileSync(pbNext), kindle: readFileSync(kindleNext) };
    const combined = trialServer(ip, root, [pb, pbNext, kindle, kindleNext]);
    writeFileSync(kindleNext, 'rebuilt while serving');
    await listen(combined, ca, async (request, dashboard) => {
        await assert.rejects(request('/release.json', { ca: [] }), /certificate|issuer|verify/i);
        for (const path of ['/', '/server.key', '/ca.pem', '/packages/', '/release.json?extra'])
            assert.equal((await request(path)).status, 404);
        assert.equal((await request('/release.json', { method: 'POST' })).status, 404);
        const response = await request('/release.json');
        assert.equal(response.status, 200);
        assert.equal(response.headers['cache-control'], 'no-store');
        const feed = JSON.parse(response.body);
        assert.deepEqual(Object.keys(feed).sort(), ['kindleNightly', 'packages', 'pocketbookNightly']);
        for (const [target, bytes] of Object.entries(expected)) {
            const entry = feed[target + 'Nightly'];
            assert.equal(entry.file, 'kobalt-' + target + '-universal-nightly-' + sha(bytes) + '.zip');
            assert.equal(entry.sha256, sha(bytes));
            assert.equal(entry.size, bytes.length);
            assert.deepEqual(entry.ota, { format: target + '-v1', buildNumber: target === 'kindle' ? 12 : 11 });
            assert.deepEqual((await request('/packages/' + entry.file)).body, bytes);
        }
        const status = await (await fetch(dashboard)).text();
        assert.match(status, /Feed checks: 1/);
        assert.match(status, /Kindle<[^\n]*ZIP requests: 1/);
        assert.match(status, /PocketBook<[^\n]*ZIP requests: 1/);
        assert.equal((await fetch(dashboard, { method: 'POST' })).status, 404);
        assert.equal((await fetch(dashboard + '/release.json')).status, 404);
    });
    for (const fault of ['empty', 'corrupt', 'truncate']) {
        await listen(trialServer(ip, root, [pb, pbNext], fault), ca, async request => {
            const feed = JSON.parse((await request('/release.json')).body);
            if (fault === 'empty') return assert.deepEqual(feed, { packages: {} });
            const entry = feed.pocketbookNightly;
            const { body } = await request('/packages/' + entry.file);
            assert.equal(body.length === entry.size, fault === 'corrupt');
            assert.notEqual(sha(body), entry.sha256);
        });
    }
});
