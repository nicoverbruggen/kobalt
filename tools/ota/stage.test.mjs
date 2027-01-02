import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { copyFileSync, mkdirSync, mkdtempSync, readdirSync, readFileSync, renameSync, rmSync, writeFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import test from 'node:test';
import { stage } from './stage.mjs';

const origin = 'https://updates.invalid';
const sha = data => createHash('sha256').update(data).digest('hex');
const version = 'v1.2-nightly.1';
const cert = 'a'.repeat(64);

function fixture(t) {
    mkdirSync('build', { recursive: true });
    const cwd = mkdtempSync(resolve('build/ota-test-'));
    t.after(() => rmSync(cwd, { force: true, recursive: true }));
    const git = (...args) => execFileSync('git', ['-c', 'core.hooksPath=/dev/null', ...args],
                                          { cwd, encoding: 'utf8' }).trim();
    const write = (name, data, mode = 0o600) => {
        mkdirSync(dirname(join(cwd, name)), { recursive: true });
        writeFileSync(join(cwd, name), data, { mode });
    };
    write('.gitignore', '/build/\n');
    write('assets/manifest.json', '{"targetVersion":"1.2"}');
    for (const name of ['cmake/source-info.cmake', 'cmake/release-version.cmake', 'tools/ci/version.sh']) {
        mkdirSync(dirname(join(cwd, name)), { recursive: true });
        copyFileSync(name, join(cwd, name));
    }
    write('cmake/android/check-notices.sh', '[[ -f "$1" && "$2" == --universal ]]');
    write('tools/ci/build.sh', 'echo "$1 $KOBALT_READER_UPDATE_URL $KOBALT_UPDATE_API_URL" > build/command');
    git('init', '-q');
    git('add', '.');
    git('-c', 'user.name=Fixture', '-c', 'user.email=test@example.invalid',
        'commit', '--no-gpg-sign', '-qm', 'Fixture');
    const commit = git('rev-parse', 'HEAD');
    const request = join(cwd, 'build/request');
    write('build/request', 'Prepare one nightly.');
    const env = { ANDROID_HOME: cwd + '/build', KOBUILD_ANDROID_BUILD_TOOLS: 'test',
                  KOBALT_ANDROID_CERT_SHA256: cert };
    write('build/build-tools/test/apksigner', '#!/bin/sh\necho "Signer #1 certificate SHA-256 digest: ' + cert + '"', 0o700);
    write('build/build-tools/test/aapt', `#!/bin/sh
echo "package: name='com.nicoverbruggen.kobalt' versionCode='1' versionName='${version}'"`, 0o700);

    function pack(target, { trial = false, missing = '', url = origin } = {}) {
        const name = target.startsWith('qt') ? 'Kobalt-' + target + '.zip'
            : target === 'android' ? 'Kobalt-android-universal.apk' : 'Kobalt-' + target + '-universal.zip';
        const dir = mkdtempSync(join(cwd, 'build/package-'));
        const add = (path, data) => {
            if (path === missing) return;
            mkdirSync(dirname(join(dir, path)), { recursive: true });
            writeFileSync(join(dir, path), Buffer.isBuffer(data) ? data : JSON.stringify(data));
        };
        const payload = Buffer.from(url + '/ota\0' + commit.slice(0, 8) + '\0');
        const identity = { version, buildNumber: 1, target, commit };
        if (target.startsWith('qt')) {
            const prefix = '.adds/kobalt/releases/current/';
            add(prefix + 'package/libraries/kobalt.so', payload);
            add(prefix + 'manifest.json', { product: 'kobalt-kobo', format: 1, target, tag: version,
                buildNumber: 1, files: { 'libraries/kobalt.so': { sha256: sha(payload) } } });
        } else if (target === 'android') {
            for (const abi of ['arm64-v8a', 'armeabi-v7a'])
                add('lib/' + abi + '/libkobalt_android_' + abi + '.so', payload);
        } else {
            const kindle = target === 'kindle';
            const root = kindle ? 'kobalt/' : 'applications/kobalt/';
            const binary = Buffer.concat([Buffer.from(url + '/release.json\0', 'utf16le'),
                                          Buffer.from(commit.slice(0, 7) + '\0')]);
            add(root + 'assets/manifest.json', { ...identity, readerOta: target + '-v1', readerTrial: trial, pocketbookRestart: 1 });
            if (kindle) {
                add('Kobalt-build.json', { ...identity, modified: false,
                    executable_sha256: { 'kindle-softfp': sha(binary), 'kindle-armhf': sha(binary) } });
                for (const abi of ['kindle-softfp', 'kindle-armhf'])
                    add(root + 'runtime/' + abi + '/bin/kobalt', binary);
            } else {
                for (const bin of ['bin', 'bin-armhf']) add(root + bin + '/kobalt', binary);
            }
        }
        const path = join(cwd, 'build/release', name);
        mkdirSync(dirname(path), { recursive: true });
        execFileSync('cmake', ['-E', 'tar', 'cf', path, '--format=zip', ...readdirSync(dir)], { cwd: dir });
        const info = { ...identity, sha256: sha(readFileSync(path)) };
        const metadata = 'build/release/build-' + target + '.json';
        write(metadata, JSON.stringify(info));
        return { info, name, metadata };
    }
    const args = ['--origin', origin];
    const upload = digest => [...args, '--upload', '--sha256', digest, '--revision', commit, '--model', 'test', '--request', request];
    const local = { cwd, env, token: () => assert.fail('Unexpected token read'),
                    send: () => assert.fail('Unexpected upload') };
    return { pack, write, args, upload, local };
}

test('verify and propose one snapshot for each target, never approve', async t => {
    const { pack, args, upload, local } = fixture(t);
    for (const target of ['qt5', 'qt6', 'android', 'pocketbook', 'kindle']) {
        const { info, name } = pack(target);
        assert.match(await stage([target, ...args], local), /no upload/);
        const titles = [];
        const send = async (url, { method, headers, body, redirect }) => {
            titles.push(body.get('title'));
            assert.equal(url, origin + '/api/agent/builds');
            assert.equal(method, 'POST');
            assert.equal(redirect, 'error');
            assert.equal(headers.Authorization, 'Bearer synthetic');
            assert.deepEqual([...body.keys()].sort(), ['file', 'model', 'otaChannel', 'request', 'title']);
            assert.equal(body.get('file').name, name);
            assert.equal(sha(Buffer.from(await body.get('file').arrayBuffer())), info.sha256);
            assert.equal(body.get('otaChannel'), 'nightly');
            assert.equal(body.get('request'), 'Prepare one nightly.');
            return Response.json({ ...info, build: target.startsWith('qt') ? target + '-ota' : target,
                approved: false, otaActive: false, otaChannel: 'nightly', id: 'b'.repeat(48) }, { status: 201 });
        };
        const proposal = { ...local, send, token: () => 'synthetic' };
        const command = [target, ...upload(info.sha256)];
        assert.match(await stage(command, proposal), /Pending/);
        assert.match(await stage([...command, '--fix', 'fix for pagination'], proposal), /Pending/);
        assert.deepEqual(titles, ['Kobalt v1.2 (nightly 1)', 'Kobalt v1.2 (nightly 1, fix for pagination)']);
    }
    await stage(['qt5', ...args, '--build'], local);
    assert.equal(readFileSync(join(local.cwd, 'build/command'), 'utf8').trim(),
                 'qt5 ' + origin + '/release.json ' + origin + '/ota');
});

test('accept the old APK name only when the universal APK is absent', async t => {
    const { pack, write, args, local } = fixture(t);
    const { name } = pack('android');
    const dir = join(local.cwd, 'build/release');
    renameSync(join(dir, name), join(dir, 'Kobalt-android-arm64.apk'));
    assert.match(await stage(['android', ...args], local), /no upload/);
    write('build/release/' + name, 'damaged');
    await assert.rejects(stage(['android', ...args], local), /metadata/);
});

test('reject stale metadata, changed sources, trial builds and unsafe upload options before token access', async t => {
    const { pack, write, args, upload, local } = fixture(t);
    const { info, metadata } = pack('qt6');
    for (const patch of [{ commit: '0'.repeat(40) }, { sha256: '0'.repeat(64) }, { buildNumber: 2 },
                         { version: 'v1.2' }, { target: 'qt5' }]) {
        write(metadata, JSON.stringify({ ...info, ...patch }));
        await assert.rejects(stage(['qt6', ...upload(info.sha256)], local), /metadata/);
    }
    write(metadata, JSON.stringify(info));
    for (const extra of [['--channel', 'stable'], ['--channel', 'beta'], ['--upload'], ['--origin', origin]])
        await assert.rejects(stage(['qt6', ...args, ...extra], local), /option|stage.mjs/i);
    await assert.rejects(stage(['qt6', ...upload(info.sha256), '--build'], local), /stage.mjs/);
    for (const fix of ['  ', 'two\nlines'])
        await assert.rejects(stage(['qt6', ...upload(info.sha256), '--fix', fix], local), /stage.mjs/);
    await assert.rejects(stage(['qt6', '--origin', 'http://updates.invalid'], local), /stage.mjs/);
    await assert.rejects(stage(['qt6', ...upload('1'.repeat(64))], local), /metadata/);
    const kindle = pack('kindle', { trial: true });
    await assert.rejects(stage(['kindle', ...upload(kindle.info.sha256)], local), /production/);
    const pb = pack('pocketbook', { url: 'https://elsewhere.invalid' });
    await assert.rejects(stage(['pocketbook', ...upload(pb.info.sha256)], local), /endpoint/);
    await assert.rejects(stage(['android', ...args, '--build'], local), /QT_ANDROID_ARMV7_PATH/);
    let apk = pack('android', { missing: 'lib/armeabi-v7a/libkobalt_android_armeabi-v7a.so' });
    await assert.rejects(stage(['android', ...upload(apk.info.sha256)], local), /unzip/);
    apk = pack('android');
    local.env.KOBALT_ANDROID_CERT_SHA256 = 'f'.repeat(64);
    await assert.rejects(stage(['android', ...upload(apk.info.sha256)], local), /signing identity/);
    write('dirty', 'dirty');
    await assert.rejects(stage(['android', ...upload(apk.info.sha256)], local), /clean checkout/);
});

test('never claim success for an active, approved, stale or incomplete receipt', async t => {
    const { pack, upload, local } = fixture(t);
    const { info } = pack('qt5');
    const pending = { ...info, id: 'b'.repeat(48), build: 'qt5-ota', approved: false,
                      otaActive: false, otaChannel: 'nightly' };
    for (const patch of [{ approved: true }, { otaActive: true }, { sha256: '' },
                         { otaChannel: 'beta' }, { id: undefined }, { buildNumber: 2 }]) {
        const send = async () => Response.json({ ...pending, ...patch }, { status: 201 });
        await assert.rejects(stage(['qt5', ...upload(info.sha256)], { ...local, send, token: () => 'synthetic' }), /receipt/);
    }
});
