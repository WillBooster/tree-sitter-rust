import fs from 'node:fs';
import path from 'node:path';

import { Language, Parser } from '@willbooster/web-tree-sitter';
import { expect, test } from 'vitest';

const Root = path.join(import.meta.dirname, '../..');
const WasmPath = path.join(Root, 'tree-sitter-rust.wasm');
await Parser.init();
const parser = new Parser();
parser.setLanguage(await Language.load(WasmPath));

// The tests load the existing Wasm build, so a check against a stale one would miss an edit that restores the slowdown.
test('uses a Wasm build built from the current parser', () => {
  const sources = [
    'tree-sitter.json',
    'grammar.js',
    'src/parser.c',
    'src/scanner.c',
    'src/frontmatter.h',
    'src/tree_sitter/parser.h',
  ].map((name) => fs.statSync(path.join(Root, name)).mtimeMs);
  expect(
    Math.max(...sources) > fs.statSync(WasmPath).mtimeMs,
    'generation inputs or src/ changed after the Wasm build was built; run `bun run build/ci`'
  ).toBe(false);
});

// Thread CPU excludes concurrent test workers and background Wasm compilation/collection.
// The ratio allows headroom over tenfold input growth while detecting quadratic work.
test.each([
  ['shebang attribute lookahead', '#!\n', '/* ordinary */ ', '[allow(dead_code)] fn f() {}', false],
  ['declaration attributes', 'fn f() { ', '#[a] ', 'let x = 1; }', false],
  ['expression attributes', 'fn f() { let x = ', '#[a] ', '1 + 2; }', false],
  ['block statement attributes', 'fn f() { ', '#[a] ', 'if true {} after(); }', false],
  ['foreign attributes', 'unsafe extern "C" { ', '#[a] ', 'safe fn f(); }', false],
  ['orphan attributes', 'mod m { ', '#[a] ', '}', true],
  ['documentation during recovery', 'fn f() { @ ', '/// docs\n', '}', true],
  ['line errors', '', '$ a\n', '', true],
  ['malformed foreign visibility', 'extern "C" { ', 'pub(in x fn f;\n', ' }', true],
  ['break operands after block comments', 'fn f() { loop { break ', '/* comment */ ', '42; } }', false],
  ['break operands after line comments', 'fn f() { loop { break ', '// comment\n', '42; } }', false],
  ['macro dollar groups', 'macro_rules! m { (', '$( a )', '*) => {}; }', false],
  ['macro dollar groups with literal gaps', 'macro_rules! m { (', '$( a ) foo ', '*) => {}; }', false],
] as const)('parses %s with bounded CPU growth', { timeout: 60_000 }, (_, prefix, line, suffix, expectedError) => {
  const small = prefix + line.repeat(2000) + suffix;
  const large = prefix + line.repeat(20_000) + suffix;
  parseCpuTime(large, expectedError);
  // Batch fast parses to keep timer noise from deciding the ratio.
  const measureSmall = (): number => parseCpuTime(small, expectedError, 5000);
  // One brief speedup during a large parse can make excessive growth look linear.
  const samples: { largeMicros: number; limitMicros: number }[] = [];
  let smallMicros = measureSmall();
  let passes = 0;
  while (samples.length < 6 && passes < 2) {
    // The faster adjacent batch guards against a lasting speed change in either direction.
    const before = smallMicros;
    const largeMicros = parseCpuTime(large, expectedError);
    smallMicros = measureSmall();
    const limitMicros = Math.min(Math.min(before, smallMicros) * 18, 5_000_000);
    samples.push({ largeMicros, limitMicros });
    if (largeMicros < limitMicros) passes++;
  }
  expect(passes, JSON.stringify(samples)).toBe(2);
});

function parseCpuTime(source: string, expectedError: boolean, minMicros = 0): number {
  const start = process.threadCpuUsage();
  let matchesExpectedError = true;
  let repetitions = 0;
  let elapsedMicros: number;
  do {
    const tree = parser.parse(source);
    if (!tree) throw new Error('The parser returned no tree');
    matchesExpectedError = tree.rootNode.hasError === expectedError && matchesExpectedError;
    tree.delete();
    repetitions++;
    const { system, user } = process.threadCpuUsage(start);
    elapsedMicros = system + user;
  } while (elapsedMicros < minMicros && repetitions < 10);
  expect(matchesExpectedError).toBe(true);
  return elapsedMicros / repetitions;
}
