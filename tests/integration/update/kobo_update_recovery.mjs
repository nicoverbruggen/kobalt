// Each worker exits before the next starts, as it would across a Nickel restart.
import assert from 'node:assert/strict';
import { execFileSync } from 'node:child_process';
import { mkdir, mkdtemp, readFile, rename, rm, symlink, writeFile } from 'node:fs/promises';
import { join } from 'node:path';

const [worker, build, probe] = process.argv.slice(2);
const root = await mkdtemp(join(build, 'ota-recovery-'));
const dir = path => mkdir(join(root, path), { recursive: true });
const read = path => readFile(join(root, path), 'utf8');
const put = (path, contents) => writeFile(join(root, path), contents);
const run = (op, ...args) => execFileSync(worker, [op, root, ...args], { encoding: 'utf8' }).trim();
const requestReturn = () => execFileSync(probe, ['request-return', root]);
const database = join(root, 'userdata/kobalt.sqlite');
const sql = statement => execFileSync('sqlite3', [database, statement], { encoding: 'utf8' }).trim();
const library = 'package/libraries/reader';
const stage = async version => {
    await dir('releases/incoming/package/libraries');
    await put('releases/incoming/' + library, version);
};
try {
    await dir('releases/current');
    await dir('providers/example');
    await put('providers/example/qt5.so', 'user module');
    await put('providers/custom.so', 'loose module');
    await dir('cache');
    await put('cache/obsolete', 'cached data');
    await put('reader-settings.json', '{"fontSize":22}');
    await put('last-boot.json', '{"book":"first"}');
    // A broken profile entry stops the copy before userdata/ exists.
    await symlink('missing-target', join(root, 'annotations'));
    assert.throws(() => run('start'));
    await assert.rejects(read('userdata/settings.json'), { code: 'ENOENT' });
    await rm(join(root, 'annotations'));
    assert.equal(run('start'), 'current');
    assert.equal(await read('userdata/settings.json'), await read('reader-settings.json'));
    assert.equal(await read('userdata/last-boot.json'), await read('last-boot.json'));
    await assert.rejects(read('userdata/cache/obsolete'), { code: 'ENOENT' });
    await put('userdata/settings.json', '{"fontSize":24}');
    assert.equal(run('start'), 'current');
    assert.equal(await read('userdata/settings.json'), '{"fontSize":24}');
    await rm(join(root, 'releases/current'), { recursive: true });
    await stage('old');
    await rename(join(root, 'releases/incoming'), join(root, 'releases/current'));
    await stage('new');
    sql("CREATE TABLE progress(page INTEGER); INSERT INTO progress VALUES (14)");
    await put('userdata/.settings', 'original');
    // Reject a partial snapshot without replacing the working reader.
    await symlink('missing-target', join(root, 'userdata/link'));
    assert.throws(() => run('prepare'));
    assert.equal(await read('releases/current/' + library), 'old');
    await rm(join(root, 'userdata/link'));
    execFileSync(probe, ['interrupt-prepare', root]);
    assert.equal(run('start'), 'recovered');
    assert.equal(await read('releases/current/' + library), 'old');
    assert.equal(sql('SELECT page FROM progress'), '14');
    await rename(join(root, 'detached'), join(root, 'releases/incoming'));
    run('prepare');
    assert.equal(await read('releases/current/' + library), 'new');
    assert.throws(() => run('prepare'));
    // The fallback can disappear between the restart check and first boot.
    for (const path of ['releases/rollback/package', 'releases/rollback']) {
        await rename(join(root, path), join(root, 'detached'));
        assert.throws(() => run('start'), { status: 1 }, path);
        assert.throws(() => run('recover'), { status: 1 }, path);
        await assert.rejects(read('releases/.trial/attempt'), { code: 'ENOENT' });
        assert.equal(await read('releases/current/' + library), 'new');
        assert.equal(await read('userdata/.settings'), 'original');
        await rename(join(root, 'detached'), join(root, path));
        assert.equal(await read('releases/rollback/userdata_backup/.settings'), 'original');
    }
    requestReturn();
    const failedAttempt = run('start').split(' ')[1];
    assert.ok(failedAttempt);
    // Restoring the profile must not undo changes made during a trial.
    assert.equal(await read('providers/example/qt5.so'), 'user module');
    await rename(join(root, 'providers/example'), join(root, 'providers/example.disabled'));
    await rm(join(root, 'providers/custom.so'));
    sql('DROP TABLE progress; PRAGMA user_version=17');
    await put('userdata/.settings', 'migrated');
    // Missing rollback data is not evidence that recovery already restored it.
    // Leave the failed trial intact so reattaching the backup allows a retry.
    for (const path of ['releases/rollback/userdata_backup', 'releases/rollback/package', 'releases/rollback']) {
        await rename(join(root, path), join(root, 'detached'));
        assert.throws(() => run('start'), { status: 1 }, path);
        assert.equal(await read('releases/.trial/attempt'), failedAttempt);
        assert.equal(await read('releases/current/' + library), 'new');
        assert.equal(await read('userdata/.settings'), 'migrated');
        assert.equal(sql('PRAGMA user_version'), '17');
        await rename(join(root, 'detached'), join(root, path));
    }
    assert.equal(run('start'), 'recovered');
    assert.equal(run('start'), 'current');
    assert.equal(await read('releases/current/' + library), 'old');
    assert.equal(await read('userdata/.settings'), 'original');
    assert.equal(sql('SELECT page FROM progress'), '14');
    assert.equal(sql('PRAGMA user_version'), '0');
    assert.equal(await read('providers/example.disabled/qt5.so'), 'user module');
    await assert.rejects(read('providers/example/qt5.so'), {code: 'ENOENT'});
    await assert.rejects(read('providers/custom.so'), {code: 'ENOENT'});
    await rename(join(root, 'providers/example.disabled'), join(root, 'providers/example'));
    await stage('new');
    run('prepare');
    assert.throws(() => run('accept', failedAttempt));
    // A rollback cannot supply the book for a new trial.
    await assert.rejects(read('releases/.trial/return-book'), { code: 'ENOENT' });
    requestReturn();
    const nextAttempt = run('start').split(' ')[1];
    assert.ok(nextAttempt);
    assert.throws(() => run('accept', failedAttempt));
    const acceptWithLock = mode => execFileSync(probe, ['accept-lock', root, nextAttempt, mode], { timeout: 5000 });
    for (const mode of ['busy', 'detached']) {
        acceptWithLock(mode);
        assert.equal(await read('releases/.trial/attempt'), nextAttempt);
    }
    assert.throws(requestReturn);
    acceptWithLock('released');
    assert.throws(() => run('accept', nextAttempt));
    sql('UPDATE progress SET page=23');
    run('recover');
    assert.equal(await read('releases/current/' + library), 'new');
    assert.equal(sql('SELECT page FROM progress'), '23');
    assert.equal(await read('providers/example/qt5.so'), 'user module');

    // Reconstruct each on-disk boundary between renames, then launch a fresh
    // recovery process. This also covers a restart during recovery itself.
    const moves = [
        ['releases/current', 'releases/rollback'],
        ['releases/.trial/userdata_backup', 'releases/rollback/userdata_backup'],
        ['releases/incoming', 'releases/current'],
        ['releases/current', 'releases/.trial/failed-release'],
        ['userdata', 'releases/.trial/failed-profile'],
        ['releases/rollback/userdata_backup', 'userdata'],
        ['releases/rollback', 'releases/current'],
    ];
    const checkBoundary = async (steps, attempted) => {
        const device = await mkdtemp(join(root, 'restart-'));
        for (const [path, name, value] of [
            ['releases/current/package', 'version', 'old'],
            ['releases/incoming/package', 'version', 'new'],
            ['releases/.trial/userdata_backup', 'settings', 'original'],
            ['userdata', 'settings', 'original'],
        ]) {
            await mkdir(join(device, path), { recursive: true });
            await writeFile(join(device, path, name), value);
        }
        for (const [from, to] of steps) {
            await rename(join(device, from), join(device, to));
            if (from === 'releases/incoming') {
                if (attempted)
                    assert.match(execFileSync(worker, ['start', device], { encoding: 'utf8' }), /^trial /);
                await writeFile(join(device, 'userdata/settings'), 'migrated');
            }
        }
        if (attempted)
            assert.equal(execFileSync(worker, ['start', device], { encoding: 'utf8' }).trim(), 'recovered');
        else
            execFileSync(worker, ['recover', device]);
        execFileSync(worker, ['recover', device]);
        assert.equal(await readFile(join(device, 'releases/current/package/version'), 'utf8'), 'old');
        assert.equal(await readFile(join(device, 'userdata/settings'), 'utf8'), 'original');
    };
    for (let count = 0; count <= moves.length; count++) {
        await checkBoundary(moves.slice(0, count), false);
        if (count >= 3)
            await checkBoundary(moves.slice(0, count), true);
    }
    // Recovery can itself stop after restoring the old reader when the
    // incoming release was never published. Only failed-profile remains.
    await checkBoundary([...moves.slice(0, 2), ...moves.slice(4)], false);
} finally {
    await rm(root, { recursive: true, force: true });
}
