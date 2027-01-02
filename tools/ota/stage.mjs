// Stage one Nightly proposal. Only the web administrator can approve it.
import { execFileSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { lstatSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { parseArgs } from 'node:util';

const root = fileURLToPath(new URL('../../', import.meta.url));
const names = {
    qt5: 'Kobalt-qt5.zip', qt6: 'Kobalt-qt6.zip',
    android: 'Kobalt-android-universal.apk',
    pocketbook: 'Kobalt-pocketbook-universal.zip', kindle: 'Kobalt-kindle-universal.zip'
};
const usage = `node tools/ota/stage.mjs TARGET --origin https://HOST [--build | --upload --revision FULL_SHA --sha256 DIGEST --model NAME --request FILE [--fix DESCRIPTION]]
TARGET: qt5, qt6, android, pocketbook or kindle
Default: check build/release locally. --build runs the release build first.
--upload reads a bearer token from stdin and proposes Nightly for web approval.
--fix appends a short description such as "fix for pagination" to the Nightly title.`;
const digest = data => createHash('sha256').update(data).digest('hex');
const mib = 1024 * 1024;

function file(path, limit) {
    const stat = lstatSync(path);
    if (!stat.isFile() || !stat.size || stat.size > limit)
        throw new Error('Invalid file or size: ' + path);
    return readFileSync(path);
}

function options(args) {
    const string = { type: 'string' };
    const flag = { type: 'boolean' };
    const { values, positionals, tokens } = parseArgs({
        args, allowPositionals: true, tokens: true,
        options: { origin: string, revision: string, sha256: string, model: string, request: string,
                   fix: string, build: flag, upload: flag, help: flag }
    });
    if (values.help) return;
    const keys = tokens.filter(t => t.kind === 'option').map(t => t.name);
    const [target] = positionals;
    if (keys.length !== new Set(keys).size || positionals.length !== 1 || !Object.hasOwn(names, target)
        || !values.origin?.startsWith('https://') || new URL(values.origin).origin !== values.origin
        || (values.upload && (values.build || !values.model?.trim() || !values.request || !values.revision || !values.sha256))
        || (values.fix !== undefined && (!values.fix.trim() || /[\r\n]/.test(values.fix)))
        || (!values.upload && (values.model || values.request || values.fix)))
        throw new Error(usage);
    return { ...values, target };
}

function checkout(cwd) {
    const env = { ...process.env };
    for (const key of ['KOBALT_RESOLVED_VERSION', 'KOBALT_SOURCE_TAGS', 'GITHUB_REF', 'CMAKE_COMMAND'])
        delete env[key];
    const run = (program, ...args) => execFileSync(program, args, { cwd, env, encoding: 'utf8' }).trim();
    if (run('git', 'status', '--porcelain', '--untracked-files=normal'))
        throw new Error('Use a clean checkout');
    const commit = run('git', 'rev-parse', 'HEAD');
    const buildNumber = Number(run('cmake', '-DPRINT_BUILD_NUMBER=ON', '-P', 'cmake/source-info.cmake'));
    const version = run('bash', 'tools/ci/version.sh');
    if (!/^v\d+\.\d+(?:\.\d+)?-nightly\.\d+$/.test(version) || !version.endsWith('.' + buildNumber))
        throw new Error('Expected a Nightly version matching the first-parent build number');
    return { commit, version, buildNumber };
}

function inspect(path, target, origin, info, env, cwd) {
    // Read named members only. No package paths are extracted into the checkout.
    const read = name => execFileSync('unzip', ['-p', path, name], { maxBuffer: 128 * mib, stdio: 'pipe' });
    const json = name => JSON.parse(read(name));
    const binary = (name, url) => {
        const bytes = read(name);
        if (!['utf8', 'utf16le'].some(enc => bytes.includes(Buffer.from(url + '\0', enc))))
            throw new Error('Wrong OTA endpoint in ' + name);
        // CI and local clones can abbreviate the same revision differently.
        const prefix = info.commit.slice(0, 7);
        let offset = bytes.indexOf(prefix);
        while (offset >= 0) {
            const id = bytes.subarray(offset, offset + 41).toString('latin1').split('\0', 1)[0];
            if (info.commit.startsWith(id)) return bytes;
            offset = bytes.indexOf(prefix, offset + 1);
        }
        throw new Error('Wrong source revision in ' + name);
    };
    const { buildNumber, version, commit } = info;
    if (target === 'android') {
        for (const abi of ['arm64-v8a', 'armeabi-v7a'])
            binary('lib/' + abi + '/libkobalt_android_' + abi + '.so', origin + '/ota');
        execFileSync('bash', ['cmake/android/check-notices.sh', path, '--universal'], { cwd });
        const expected = env.KOBALT_ANDROID_CERT_SHA256?.toLowerCase();
        if (!/^[0-9a-f]{64}$/.test(expected) || !env.ANDROID_HOME || !env.KOBUILD_ANDROID_BUILD_TOOLS)
            throw new Error('Provide the Android SDK build tools and expected release certificate SHA-256');
        const tools = join(env.ANDROID_HOME, 'build-tools', env.KOBUILD_ANDROID_BUILD_TOOLS);
        const report = execFileSync(join(tools, 'apksigner'), ['verify', '--print-certs', path], { encoding: 'utf8' });
        const signers = [...report.matchAll(/^Signer #\d+ certificate SHA-256 digest: ([0-9a-f]{64})$/gmi)];
        if (signers.length !== 1 || signers[0][1].toLowerCase() !== expected)
            throw new Error('Unexpected Android signing identity');
        const identity = execFileSync(join(tools, 'aapt'), ['dump', 'badging', path], { encoding: 'utf8' });
        if (!identity.startsWith("package: name='com.nicoverbruggen.kobalt' versionCode='" + buildNumber
                                 + "' versionName='" + version + "'"))
            throw new Error('Wrong Android package or version');
    } else if (target.startsWith('qt')) {
        const prefix = '.adds/kobalt/releases/current/';
        const manifest = json(prefix + 'manifest.json');
        const payload = binary(prefix + 'package/libraries/kobalt.so', origin + '/ota');
        if (manifest.product !== 'kobalt-kobo' || manifest.format !== 1 || manifest.target !== target
            || manifest.tag !== version || manifest.buildNumber !== buildNumber
            || manifest.files?.['libraries/kobalt.so']?.sha256 !== digest(payload))
            throw new Error('Wrong Kobo manifest or payload');
    } else {
        const kindle = target === 'kindle';
        const prefix = kindle ? 'kobalt/' : 'applications/kobalt/';
        const manifest = json(prefix + 'assets/manifest.json');
        if ((!kindle && manifest.pocketbookRestart !== 1) || manifest.readerTrial || manifest.readerOta !== target + '-v1'
            || manifest.version !== version || manifest.buildNumber !== buildNumber)
            throw new Error('Expected a production reader OTA manifest');
        const build = kindle && json('Kobalt-build.json');
        if (kindle && (build.modified !== false || build.readerTrial || build.target !== target
                       || build.version !== version || build.buildNumber !== buildNumber
                       || !/^[a-f0-9]{7,40}$/.test(build.commit) || !commit.startsWith(build.commit)))
            throw new Error('Wrong Kindle build identity');
        for (const abi of kindle ? ['kindle-softfp', 'kindle-armhf'] : ['bin', 'bin-armhf']) {
            const dir = kindle ? 'runtime/' + abi + '/bin' : abi;
            const bytes = binary(prefix + dir + '/kobalt', origin + '/release.json');
            if (kindle && digest(bytes) !== build.executable_sha256?.[abi])
                throw new Error('Wrong Kindle executable digest');
        }
    }
}

async function propose(opts, info, bytes, send, token) {
    const { target, origin, model, request } = opts;
    const body = new FormData();
    body.set('file', new Blob([bytes]), names[target]);
    const [version] = info.version.split('-nightly.');
    const suffix = opts.fix ? ', ' + opts.fix.trim() : '';
    body.set('title', `Kobalt ${version} (nightly ${info.buildNumber}${suffix})`);
    body.set('otaChannel', 'nightly');
    const message = new TextDecoder('utf-8', { fatal: true }).decode(file(request, 20000));
    if (!message.trim() || message.length > 5000 || model.length > 64)
        throw new Error('Expected a model up to 64 characters and a request of 1–5000 characters');
    body.set('model', model);
    body.set('request', message);
    const secret = token().trim();
    if (!secret || /\s/.test(secret)) throw new Error('Expected one token on stdin');
    const response = await send(origin + '/api/agent/builds', {
        method: 'POST', body, redirect: 'error', signal: AbortSignal.timeout(300000),
        headers: { Authorization: 'Bearer ' + secret, Accept: 'application/json' }
    });
    if (response.status !== 201) throw new Error('Unexpected HTTP status ' + response.status);
    const result = await response.json();
    if (result.approved !== false || result.otaActive !== false || result.otaChannel !== 'nightly'
        || result.build !== (target.startsWith('qt') ? target + '-ota' : target)
        || result.buildNumber !== info.buildNumber || result.version !== info.version
        || result.sha256 !== info.sha256 || typeof result.id !== 'string' || !/^[a-f0-9]{48}$/.test(result.id))
        throw new Error('Unexpected upload receipt. Check Admin before retrying.');
    return 'Pending web approval: ' + result.id;
}

export async function stage(args, { cwd = root, send = fetch, token = readToken, env = process.env } = {}) {
    const opts = options(args);
    if (!opts) return usage;
    const { target, origin } = opts;
    if (opts.build && (process.env.KOBALT_RESOLVED_VERSION || process.env.KOBALT_SOURCE_TAGS
                       || process.env.KOBALT_UPDATE_TEST_SERVER || process.env.KOBALT_ANDROID_EVAL))
        throw new Error('Unset test and version overrides before building');
    const expected = checkout(cwd);
    if (opts.revision !== undefined && expected.commit !== opts.revision)
        throw new Error('Revision must match the full checkout commit');
    if (opts.build) {
        if (target === 'android' && !env.QT_ANDROID_ARMV7_PATH)
            throw new Error('Set QT_ANDROID_ARMV7_PATH for the universal Android build');
        execFileSync('bash', ['tools/ci/build.sh', target], {
            cwd, stdio: ['ignore', 'inherit', 'inherit'],
            env: { ...env, KOBALT_READER_TRIAL_CA: '', KOBALT_READER_UPDATE_URL: origin + '/release.json',
                   KOBALT_UPDATE_API_URL: origin + '/ota', KOBALT_ANDROID_UPDATE_API_URL: origin + '/ota' }
        });
    }
    const dir = join(cwd, 'build/release');
    let path = join(dir, names[target]);
    // Older CI builds used the ARM64 filename for the same two-ABI package.
    if (target === 'android' && !opts.build && !lstatSync(path, { throwIfNoEntry: false }))
        path = join(dir, 'Kobalt-android-arm64.apk');
    const info = JSON.parse(file(join(dir, 'build-' + target + '.json'), 65536));
    const bytes = file(path, (target === 'android' ? 512 : 128) * mib);
    if (info.target !== target || info.sha256 !== digest(bytes)
        || (opts.sha256 !== undefined && opts.sha256 !== info.sha256)
        || Object.keys(expected).some(key => info[key] !== expected[key]))
        throw new Error('Package or metadata does not match ' + expected.commit);
    // Inspect exactly the bytes that will be sent, even if a concurrent build replaces its output.
    const temp = mkdtempSync(join(cwd, 'build/ota-check-'));
    try {
        const snapshot = join(temp, names[target]);
        writeFileSync(snapshot, bytes);
        inspect(snapshot, target, origin, info, env, cwd);
    } finally {
        rmSync(temp, { recursive: true, force: true });
    }
    const current = checkout(cwd);
    if (Object.keys(expected).some(key => current[key] !== expected[key]))
        throw new Error('Checkout changed during verification');
    if (opts.upload) return propose(opts, info, bytes, send, token);
    return [target, info.version, info.commit, info.sha256, 'verified locally, no upload'].join(' ');
}

function readToken() {
    if (process.stdin.isTTY) throw new Error('Pipe the token on stdin');
    return readFileSync(0, 'utf8');
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href)
    stage(process.argv.slice(2)).then(console.log).catch(error => {
        console.error(error.message);
        process.exitCode = 1;
    });
