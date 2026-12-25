import { Language, Parser, type Tree } from '@willbooster/web-tree-sitter';
import { expect, test } from 'vitest';

import { fieldNodes } from '../helpers/ast.js';
import { position } from '../helpers/position.js';

test('parses concrete declarations', async () => {
  await Parser.init();
  const language = await Language.load('tree-sitter-rust.wasm');
  const parser = new Parser();
  parser.setLanguage(language);
  const source = 'const VALUE: i32 = 1; struct S; enum E { A } fn f() { let x = VALUE; x; } mod nested { fn g() {} }';
  const tree = parser.parse(source)!;
  try {
    expect(tree.rootNode.hasError).toBe(false);
  } finally {
    tree.delete();
    parser.delete();
  }
});

test('parses qualified extern declarations without accepting their qualifiers elsewhere', async () => {
  await Parser.init();
  const language = await Language.load('tree-sitter-rust.wasm');
  const parser = new Parser();
  parser.setLanguage(language);
  const items = [
    'fn ordinary();',
    'pub async fn imported() -> u8;',
    'type Opaque;',
    'type Shared = crate::Shared;',
    'pub /* before */ safe /* after */ fn safe_function();',
    'static ORDINARY: i32;',
    'crate /* visibility */ safe fn legacy_function();',
    'crate safe static LEGACY_SAFE: i32;',
    'crate unsafe static LEGACY_UNSAFE: i32;',
    'pub(self) safe fn local();',
    'pub(super) safe fn parent();',
    'pub(in crate /* path */ :: r#outer) safe fn raw_path();',
    'pub(crate) safe static SAFE: i32;',
    'pub(in /* outer /* inner */ comment */ crate) unsafe static UNSAFE: i32;',
  ].flatMap((item) => [item, `#[allow(unused)] /* bridge */ #[cfg(all())] ${item}`]);
  const foreignSource = `unsafe extern "C" { ${items.join('\n')} }`;
  const source = `mod r#outer { ${foreignSource} }`;
  const tree = parser.parse(source)!;
  try {
    expect(tree.rootNode.hasError).toBe(false);
    for (const invalid of ['safe fn f();', 'safe static X: i32;', 'unsafe static X: i32;'].flatMap((item) => [
      item,
      `#[a] #[b] ${item}`,
    ])) {
      const invalidTree = parser.parse(invalid)!;
      try {
        expect(invalidTree.rootNode.hasError, invalid).toBe(true);
      } finally {
        invalidTree.delete();
      }
    }
  } finally {
    tree.delete();
    parser.delete();
  }
});

test('parses attributed struct pattern fields and turbofish', async () => {
  await Parser.init();
  const language = await Language.load('tree-sitter-rust.wasm');
  const parser = new Parser();
  parser.setLanguage(language);
  let tree: Tree | undefined;
  const source =
    'enum Record<T> { Item { key: T, value: T } } fn read(value: Record<i32>) { let Record::Item::<i32> { #[allow(unused)] key, value: result } = value; }';
  try {
    tree = parser.parse(source)!;
    expect(tree.rootNode.hasError).toBe(false);
    expect(fieldNodes(tree.rootNode, 'struct_pattern', 'type', 'generic_type').map((node) => node.text)).toEqual([
      'Record::Item::<i32>',
    ]);
    const attributedFields = tree.rootNode
      .descendantsOfType('field_pattern')
      .filter(
        (node) =>
          node.childForFieldName('name')?.type === 'shorthand_field_identifier' &&
          node.children.some((child) => child.type === 'attribute_item')
      );
    expect(
      attributedFields.flatMap((node) =>
        node.children.filter((child) => child.type === 'attribute_item').map((child) => child.text)
      )
    ).toEqual(['#[allow(unused)]']);
    expect(attributedFields.map((node) => node.childForFieldName('name')!.text)).toEqual(['key']);
  } finally {
    tree?.delete();
    parser.delete();
  }
});

test('parses anonymous free constants and named associated constant fields', async () => {
  await Parser.init();
  const language = await Language.load('tree-sitter-rust.wasm');
  const parser = new Parser().setLanguage(language);
  const source = `const _: u8 = 1;
mod nested { const _: u8 = 2; }
struct S;
impl S {
  #[allow(unused)] pub const VALUE: u8 = { const _: u8 = 3; 4 };
  fn method() { const _: u8 = 5; }
}
trait T {
  const REQUIRED: u8;
  const r#type: u8 = { const _: u8 = 6; 7 };
  fn method() { const _: u8 = 8; }
}
fn following() {}
`;
  const tree = parser.parse(source)!;
  try {
    expect(tree.rootNode.hasError).toBe(false);
    const constItems = tree.rootNode
      .descendantsOfType('const_item')
      .filter(
        (node) => node.childForFieldName('name')?.type === 'identifier' && node.childForFieldName('type')?.isNamed
      );
    const names = constItems.map((node) => node.childForFieldName('name')!);
    expect(names.map((node) => node.text)).toEqual(['_', '_', 'VALUE', '_', '_', 'REQUIRED', 'r#type', '_', '_']);
    const expected = [...source.matchAll(/\bconst ([A-Za-z_][A-Za-z_0-9#]*):/g)].map((match) => {
      const start = match.index + 'const '.length;
      return [
        match[1],
        start,
        start + match[1]!.length,
        position(source, start),
        position(source, start + match[1]!.length),
      ];
    });
    expect(
      names.map((node) => [node.text, node.startIndex, node.endIndex, node.startPosition, node.endPosition])
    ).toEqual(expected);
    expect(constItems.map((node) => node.childForFieldName('type')!.text)).toEqual(
      Array.from({ length: 9 }, () => 'u8')
    );
    const associated = tree.rootNode
      .descendantsOfType('const_item')
      .find((node) => node.childForFieldName('name')?.text === 'VALUE')!;
    expect(associated.childForFieldName('value')?.text).toBe('{ const _: u8 = 3; 4 }');
    const lists = tree.rootNode
      .descendantsOfType(['impl_item', 'trait_item'])
      .map((node) => node.childForFieldName('body'));
    expect(lists.map((node) => node?.type)).toEqual(['declaration_list', 'declaration_list']);
  } finally {
    tree.delete();
    parser.delete();
  }
});

const associatedConstantSources = [
  'struct S; impl S { const VALUE: u8 = 1; fn retained() {} }',
  'struct S; impl S { pub const VALUE: u8 = 1; fn retained() {} }',
  'struct S; impl S { #[allow(unused)] const VALUE: u8 = 1; fn retained() {} }',
  'trait T { const VALUE: u8; fn retained() {} }',
  'trait T { const VALUE: u8 = 1; fn retained() {} }',
  'trait T { #[allow(unused)] const VALUE: u8; fn retained() {} }',
  'trait T { const VALUE: u8; fn retained() {} } struct S; impl T for S { const VALUE: u8 = 1; fn retained() {} }',
];

test.each(associatedConstantSources.flatMap((source) => ['VALUE', '_', 'r#_'].map((name) => ({ source, name }))))(
  'parses associated constant name $name in $source and preserves neighboring declarations',
  async ({ source: declaration, name }) => {
    await Parser.init();
    const language = await Language.load('tree-sitter-rust.wasm');
    const parser = new Parser().setLanguage(language);
    const start = declaration.lastIndexOf('VALUE');
    const source =
      declaration.slice(0, start) + name + declaration.slice(start + 'VALUE'.length) + '\nfn following() {}\n';
    const invalid = name !== 'VALUE';
    const tree = parser.parse(source)!;
    try {
      expect(tree.rootNode.hasError, source).toBe(invalid);
      const functions = fieldNodes(tree.rootNode, 'function_item', 'name', 'identifier');
      for (const expected of ['retained', 'following']) {
        const nameStart = source.lastIndexOf(expected);
        expect(
          functions.some(
            (node) =>
              node.text === expected && node.startIndex === nameStart && node.endIndex === nameStart + expected.length
          )
        ).toBe(true);
      }
      if (!invalid) {
        expect(
          fieldNodes(tree.rootNode, 'const_item', 'name', 'identifier').some(
            (node) => node.text === 'VALUE' && node.startIndex === start
          )
        ).toBe(true);
      }
    } finally {
      tree.delete();
      parser.delete();
    }
  }
);
