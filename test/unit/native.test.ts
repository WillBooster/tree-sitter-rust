import { randomUUID } from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';

import { afterAll, beforeAll, describe } from 'vitest';

import { testCommand } from './run.js';

describe.concurrent('native Rust parser', () => {
  const cache = path.resolve(import.meta.dirname, '../../.tmp', `rust-${randomUUID()}`);

  beforeAll(() => {
    // Discovery must ignore other Rust grammars configured on the developer's machine.
    fs.mkdirSync(cache);
    fs.writeFileSync(path.join(cache, 'config.json'), JSON.stringify({ 'parser-directories': [cache] }));
  });

  afterAll(() => fs.rmSync(cache, { force: true, recursive: true }));

  testCommand('parses the corpus in test/corpus as expected', ['script/tree-sitter', 'test'], 300_000, cache);

  testCommand(
    'fails to parse exactly the real-world Rust files in script/known-failures.txt',
    ['script/parse-examples', '--check', '--test-cache'],
    1_800_000,
    cache
  );
});
