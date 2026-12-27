import { readFileSync } from 'node:fs';

import { Language, Parser } from '@willbooster/web-tree-sitter';
import { expect, test } from 'vitest';

import { fieldNodes } from '../helpers/ast.js';

const LiteralTypes = [
  'boolean_literal',
  'char_literal',
  'float_literal',
  'integer_literal',
  'raw_string_literal',
  'string_literal',
];

test('preserves numeric suffixes and following string boundaries in macro tokens', async () => {
  await Parser.init();
  const language = await Language.load('tree-sitter-rust.wasm');
  const parser = new Parser();
  parser.setLanguage(language);
  const source = readFileSync(new URL('../fixtures/numericSuffixes.rs', import.meta.url), 'utf8');
  const tree = parser.parse(source);
  try {
    expect(tree?.rootNode.hasError).toBe(false);
    expect(tree!.rootNode.descendantsOfType(LiteralTypes).map((node) => [node.type, node.text])).toEqual([
      ['integer_literal', '123c'],
      ['string_literal', '"foo"'],
      ['integer_literal', '123b'],
      ['string_literal', '"foo"'],
      ['integer_literal', '123r'],
      ['string_literal', '"foo"'],
      ['float_literal', '1.0c'],
      ['string_literal', '"foo"'],
      ['float_literal', '1.5b'],
      ['string_literal', '"foo"'],
      ['float_literal', '1e3r'],
      ['string_literal', '"foo"'],
      ['integer_literal', '123duration'],
      ['integer_literal', '0xff_duration'],
      ['integer_literal', '0o7duration'],
      ['integer_literal', '0b1duration'],
      ['integer_literal', '7类型'],
      ['integer_literal', '8_unit'],
      ['float_literal', '1.25duration'],
      ['float_literal', '1.25类型'],
      ['float_literal', '1e3duration'],
      ['float_literal', '2.5_unit'],
      ['float_literal', '3.0f64unit'],
      ['float_literal', '1.0f64'],
      ['float_literal', '1e3f32'],
      ['integer_literal', '123u128'],
      ['float_literal', '1.0'],
      ['raw_string_literal', 'r"raw"'],
      ['float_literal', '2.0'],
      ['raw_string_literal', 'br"byte"'],
      ['float_literal', '3.0'],
      ['raw_string_literal', 'cr"c"'],
      ['float_literal', '4.0'],
      ['raw_string_literal', 'r#"raw"#'],
      ['float_literal', '1e3efoo'],
      ['float_literal', '1e3Efoo'],
      ['float_literal', '1.0e3efoo'],
      ['float_literal', '1.0E3Efoo'],
      ['integer_literal', '0x1efoo'],
      ['integer_literal', '0_unit'],
      ['integer_literal', '0_foo'],
      ['integer_literal', '00bfoo'],
      ['float_literal', '1e3_类型'],
      ['float_literal', '1.0e3_efoo'],
      ['integer_literal', '0x1g\u0301'],
      ['integer_literal', '0x1_类型'],
      ['integer_literal', '0x__1类型'],
      ['integer_literal', '0b__1unit'],
      ['integer_literal', '0o__7unit'],
    ]);
  } finally {
    tree?.delete();
    parser.delete();
  }
});

test('separates chained tuple fields from floating-point literals', async () => {
  await Parser.init();
  const language = await Language.load('tree-sitter-rust.wasm');
  const parser = new Parser();
  parser.setLanguage(language);
  try {
    const tree = parser.parse(
      'struct Tuple(u32); fn main() { let t=((1u32, 2.1e-3),); let _=t.0.1; let _=Tuple { 0: 1 }; }'
    )!;
    try {
      expect(tree.rootNode.hasError).toBe(false);
      const fields = fieldNodes(tree.rootNode, ['field_expression', 'field_initializer'], 'field', 'integer_literal');
      expect(fields.map((node) => [node.type, node.text])).toEqual([
        ['integer_literal', '1'],
        ['integer_literal', '0'],
        ['integer_literal', '0'],
      ]);
      expect(
        tree.rootNode
          .descendantsOfType(LiteralTypes)
          .filter((node) => !node.parent?.childForFieldName('field')?.equals(node))
          .map((node) => node.text)
      ).toEqual(['1u32', '2.1e-3', '1']);
    } finally {
      tree.delete();
    }
  } finally {
    parser.delete();
  }
});
