import assert from 'node:assert/strict';
import { execFile, execFileSync } from 'node:child_process';
import { mkdir, mkdtemp, readFile, readdir, rm, writeFile, copyFile } from 'node:fs/promises';
import path from 'node:path';
import { promisify } from 'node:util';
import { fileURLToPath } from 'node:url';
import test from 'node:test';

const run = promisify(execFile);
const script = fileURLToPath(new URL('baseline.cmake', import.meta.url));
const buildRoot = path.resolve(path.dirname(script), '../../build');
const presets = {
    version: 3,
    configurePresets: ['mac', 'linux'].map(name => ({
        name, generator: 'Ninja', binaryDir: '${sourceDir}/../../build/desktop-' + name
    }))
};

test('baseline worktrees share the build and record their own captures', async t => {
    await mkdir(buildRoot, { recursive: true });
    const scratch = await mkdtemp(path.join(buildRoot, 'baseline-test-'));
    t.after(() => rm(scratch, { recursive: true, force: true }));
    const root = path.join(scratch, 'checkout');
    const sibling = path.join(scratch, 'sibling');
    const qt = path.join(scratch, 'qt');
    const qtDir = path.join(qt, 'lib/cmake/Qt6');
    const log = path.join(scratch, 'calls');
    const gitEnv = {
        ...process.env,
        GIT_CONFIG_NOSYSTEM: '1', GIT_CONFIG_GLOBAL: '/dev/null',
        GIT_AUTHOR_NAME: 'Fixture', GIT_AUTHOR_EMAIL: 'fixture@example.invalid',
        GIT_COMMITTER_NAME: 'Fixture', GIT_COMMITTER_EMAIL: 'fixture@example.invalid'
    };
    function git(...args) {
        return execFileSync('git', args, { cwd: root, env: gitEnv, encoding: 'utf8' }).trim();
    }
    await mkdir(qtDir, { recursive: true });
    await writeFile(path.join(qtDir, 'Qt6Config.cmake'), '');
    await writeFile(path.join(qtDir, 'Qt6ConfigVersion.cmake'), 'fake package');
    for (const dir of ['platforms/desktop', 'cmake', 'tools/review', 'tests/fixtures', 'assets'])
        await mkdir(path.join(root, dir), { recursive: true });
    await copyFile(script, path.join(root, 'tools/review/baseline.cmake'));
    for (const helper of ['release-version.cmake', 'source-info.cmake'])
        await copyFile(path.resolve(path.dirname(script), '../../cmake', helper), path.join(root, 'cmake', helper));
    await writeFile(path.join(root, 'assets/manifest.json'), '{"version":"v1.0"}');
    await writeFile(path.join(root, 'platforms/desktop/CMakePresets.json'), JSON.stringify(presets));
    await writeFile(path.join(root, 'platforms/desktop/CMakeLists.txt'), [
        'cmake_minimum_required(VERSION 3.22)',
        'project(BaselineFixture NONE)',
        'if(NOT "${KOBALT_SDK_ID}" STREQUAL "$ENV{KOBALT_SDK_ID}")',
        '    message(FATAL_ERROR "SDK identity was not forwarded")',
        'endif()',
        'file(READ "../../source-info.json" info)',
        'string(JSON version GET "${info}" version)',
        'if(NOT version STREQUAL "$ENV{BASELINE_FIXTURE_VERSION}")',
        '    message(FATAL_ERROR "Missing export version")',
        'endif()',
        'add_custom_target(kobalt-desktop-tests',
        '    COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_CURRENT_SOURCE_DIR}/build-fixture.cmake")'
    ].join('\n'));
    await writeFile(path.join(root, 'platforms/desktop/build-fixture.cmake'), [
        'file(APPEND "$ENV{BASELINE_TEST_LOG}" "build\n")',
        'if("$ENV{BASELINE_TEST_FAIL}" STREQUAL "1")',
        '    message(FATAL_ERROR "Simulated build failure")',
        'endif()',
        'file(WRITE "kobalt-desktop-tests" "fixture")'
    ].join('\n'));
    await writeFile(path.join(root, 'tests/fixtures/screenshot-books.json'),
        '{"fixture":{"filename":"book.epub","sha256":"' +
        'f6e0a1e2ac41945a9aa7ff8a8aaa0cebc12a3bcc981a929ad5cf810a090e11ae"}}');
    await writeFile(path.join(root, 'platforms/desktop/prepare-screenshot-books.cmake'), [
        'if(EXISTS "${OUTPUT}/book.epub")',
        '    message(FATAL_ERROR "The mismatched fixture was copied")',
        'endif()'
    ].join('\n'));
    await writeFile(path.join(root, 'platforms/desktop/run-test.cmake'), [
        'if(NOT EXISTS "${TEST_EXECUTABLE}" OR NOT IS_DIRECTORY "${TEST_TMP_ROOT}")',
        '    message(FATAL_ERROR "Missing binary or capture scratch")',
        'endif()',
        'list(GET TEST_ARGUMENTS 1 output)',
        'set(mode full)',
        'if(NOT "$ENV{KOBALT_GALLERY_CASE}" STREQUAL "")',
        '    string(APPEND output "-cases")',
        '    set(mode cases)',
        'elseif(NOT "$ENV{KOBALT_GALLERY_SCENE}" STREQUAL "")',
        '    if(NOT EXISTS "${output}/manifest.json")',
        '        message(FATAL_ERROR "Missing full scene index")',
        '    endif()',
        '    string(APPEND output "-scenes")',
        '    set(mode scenes)',
        'endif()',
        'file(APPEND "$ENV{BASELINE_TEST_LOG}" "${mode}\n")',
        'file(MAKE_DIRECTORY "${output}")',
        'file(WRITE "${output}/manifest.json" "{}")'
    ].join('\n'));
    await writeFile(path.join(root, 'tools/review/review.mjs'), [
        'import { copyFile } from "node:fs/promises";',
        'const args = process.argv.slice(2);',
        'await copyFile(args[args.indexOf("--source") + 1] + "/manifest.json", "recorded.json");'
    ].join('\n'));

    git('init', '-q', '-b', 'develop');
    git('add', '.');
    git('-c', 'commit.gpgsign=false', '-c', 'core.hooksPath=/dev/null', 'commit', '-qm', 'fixture');
    git('worktree', 'add', '-q', '--detach', sibling, 'HEAD');
    await mkdir(path.join(root, 'build/screenshot-books'), { recursive: true });
    await writeFile(path.join(root, 'build/screenshot-books/book.epub'), 'stale fixture');

    const runBaseline = (cwd, selection = '-DCASES=fixture', extraEnv, qtPrefix = qt) =>
        run('cmake', [selection, '-DQT=' + qtPrefix, '-P', 'tools/review/baseline.cmake'], {
            cwd, env: { ...gitEnv, BASELINE_TEST_LOG: log, BASELINE_FIXTURE_VERSION: 'v1.0', KOBALT_SDK_ID: 'fixture-sdk', ...extraEnv }
        });

    const concurrent = await Promise.all([runBaseline(root), runBaseline(sibling)]);
    assert.equal(concurrent.filter(result => result.stdout.includes('Building screenshot baseline')).length, 1);
    assert.equal(concurrent.filter(result => result.stdout.includes('Reusing screenshot baseline')).length, 1);
    assert.equal(await readFile(path.join(root, 'recorded.json'), 'utf8'), '{}');
    assert.equal(await readFile(path.join(sibling, 'recorded.json'), 'utf8'), '{}');

    await runBaseline(root, '-DSCENES=fixture');
    await runBaseline(sibling, '-DSCENES=fixture');
    assert.deepEqual((await readFile(log, 'utf8')).trim().split('\n'),
        ['build', 'cases', 'cases', 'full', 'scenes', 'scenes']);
    assert.deepEqual(await readdir(path.join(root, 'build/review-base')), []);
    assert.deepEqual(await readdir(path.join(sibling, 'build/review-base')), []);

    // An extra PATH directory matters only when it changes a selected build tool.
    const bin = path.join(scratch, 'bin');
    await mkdir(bin);
    const pathEnv = { PATH: bin + path.delimiter + process.env.PATH };
    assert.match((await runBaseline(sibling, undefined, pathEnv)).stdout, /Reusing screenshot baseline/);
    await writeFile(path.join(bin, 'zip'), '#!/bin/sh\nexit 1\n', { mode: 0o755 });
    assert.match((await runBaseline(sibling, undefined, pathEnv)).stdout, /Building screenshot baseline/);

    const driver = path.join(bin, 'fixture-cxx');
    const compilerEnv = { ...pathEnv, CXX: 'fixture-cxx' };
    await writeFile(driver, '#!/bin/sh\necho fixture-compiler\n', { mode: 0o755 });
    assert.match((await runBaseline(root, undefined, compilerEnv)).stdout, /Building screenshot baseline/);
    assert.match((await runBaseline(sibling, undefined, compilerEnv)).stdout, /Reusing screenshot baseline/);
    await writeFile(driver, '#!/bin/sh\n# replacement\necho fixture-compiler\n');
    assert.match((await runBaseline(sibling, undefined, compilerEnv)).stdout, /Building screenshot baseline/);

    // A changed toolchain environment must miss; a failed producer may retry.
    const variant = { CXXFLAGS: '-DFIXTURE_VARIANT=1' };
    await assert.rejects(runBaseline(root, '-DCASES=fixture', { ...variant, BASELINE_TEST_FAIL: '1' }),
        /Could not prepare screenshot baseline/);
    assert.match((await runBaseline(root, '-DCASES=fixture', variant)).stdout, /Building screenshot baseline/);
    assert.match((await runBaseline(sibling, '-DCASES=fixture', variant)).stdout, /Reusing screenshot baseline/);

    const toolchain = path.join(scratch, 'toolchain.cmake');
    await writeFile(toolchain, 'set(FIXTURE_TOOLCHAIN first)\n');
    const toolchainEnv = { CMAKE_TOOLCHAIN_FILE: toolchain };
    assert.match((await runBaseline(root, '-DCASES=fixture', toolchainEnv)).stdout, /Building screenshot baseline/);
    assert.match((await runBaseline(sibling, '-DCASES=fixture', toolchainEnv)).stdout, /Reusing screenshot baseline/);
    await writeFile(toolchain, 'set(FIXTURE_TOOLCHAIN second)\n');
    assert.match((await runBaseline(root, '-DCASES=fixture', toolchainEnv)).stdout, /Building screenshot baseline/);
    const prefixes = qt + ';' + path.join(scratch, 'other-deps');
    const preset = process.platform === 'darwin' ? 'mac' : 'linux';
    const candidate = path.join(sibling, 'build', 'desktop-' + preset);
    await mkdir(candidate, { recursive: true });
    await writeFile(path.join(candidate, 'CMakeCache.txt'),
        'Qt6_DIR:PATH=' + qtDir + '\nCMAKE_PREFIX_PATH:UNINITIALIZED=' + prefixes + '\n');
    assert.match((await runBaseline(root, undefined, {}, prefixes)).stdout, /Building screenshot baseline/);
    assert.match((await runBaseline(sibling, undefined, {}, '')).stdout, /Reusing screenshot baseline/);
    await writeFile(path.join(qtDir, 'Qt6Config.cmake'), '# Reinstalled Qt with the same version');
    assert.match((await runBaseline(root)).stdout, /Building screenshot baseline/);

    const legacy = path.join(root, 'platforms/desktop');
    const project = await readFile(path.join(legacy, 'CMakeLists.txt'), 'utf8');
    await writeFile(path.join(root, 'CMakeLists.txt'), project.replace('../../source-info.json', 'source-info.json'));
    await writeFile(path.join(root, 'CMakePresets.json'), JSON.stringify(presets).replaceAll('../../build/', 'build/'));
    await copyFile(path.join(legacy, 'build-fixture.cmake'), path.join(root, 'build-fixture.cmake'));
    git('rm', '-q', 'platforms/desktop/CMakeLists.txt', 'platforms/desktop/CMakePresets.json');
    git('add', 'CMakeLists.txt', 'CMakePresets.json', 'build-fixture.cmake');
    await writeFile(path.join(root, 'assets/manifest.json'), '{"targetVersion":"1.0"}');
    git('-c', 'commit.gpgsign=false', '-c', 'core.hooksPath=/dev/null', 'commit', '-qam', 'nightly');
    assert.match((await runBaseline(root, undefined, { BASELINE_FIXTURE_VERSION: 'v1.0-nightly.2' })).stdout,
        /Building screenshot baseline/);
    git('tag', 'v1.0-beta.2');
    assert.match((await runBaseline(root, undefined, { BASELINE_FIXTURE_VERSION: 'v1.0-beta.2' })).stdout,
        /Building screenshot baseline/);

    git('mv', 'platforms/desktop', 'cmake/desktop');
    git('-c', 'commit.gpgsign=false', '-c', 'core.hooksPath=/dev/null', 'commit', '-qm', 'move build helpers');
    const current = { BASELINE_FIXTURE_VERSION: 'v1.0-nightly.3' };
    assert.match((await runBaseline(root, undefined, current)).stdout, /Building screenshot baseline/);
    assert.match((await runBaseline(root, undefined, current)).stdout, /Reusing screenshot baseline/);
});
