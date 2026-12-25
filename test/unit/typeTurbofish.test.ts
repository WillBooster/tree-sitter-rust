import { Language, Parser } from '@willbooster/web-tree-sitter';
import { expect, test } from 'vitest';

test.each([
  ['type Values = Vec::<u8>;', 'Vec', '<u8>'],
  ['type Object = dyn Trait::<u8>;', 'Trait', '<u8>'],
  ['fn make() -> impl Trait::<u8> {}', 'Trait', '<u8>'],
  ['fn bounded<T: Trait::<u8>>() {}', 'Trait', '<u8>'],
  ['type Values = std::vec::Vec::<u8>;', 'std::vec::Vec', '<u8>'],
  ['fn take(value: Vec::<u8>) {}', 'Vec', '<u8>'],
  ['fn make() -> Vec::<u8> { Vec::new() }', 'Vec', '<u8>'],
  ['struct Container(Vec::<u8>);', 'Vec', '<u8>'],
  ['fn main() { let _: Vec::<u8>; }', 'Vec', '<u8>'],
  ['fn main() { let _ = value as Pointer::<u8>; }', 'Pointer', '<u8>'],
  ['fn check<T>() where Vec::<T>: Clone {}', 'Vec', '<T>'],
  ['impl<T> Trait::<T> for Container::<T> {}', 'Trait', '<T>'],
  ["type Value<T> = T::Item::<'static>;", 'T::Item', "<'static>"],
])('parses turbofish types and their public fields in %s', async (source, name, argumentsText) => {
  await Parser.init();
  const parser = new Parser();
  const language = await Language.load('tree-sitter-rust.wasm');
  parser.setLanguage(language);
  const tree = parser.parse(source)!;
  try {
    expect(tree.rootNode.hasError).toBe(false);
    const genericType = tree.rootNode
      .descendantsOfType('generic_type')
      .find(
        (node) =>
          node.childForFieldName('type')?.isNamed && node.childForFieldName('type_arguments')?.type === 'type_arguments'
      )!;
    expect([
      ['type', genericType.childForFieldName('type')!.text],
      ['arguments', genericType.childForFieldName('type_arguments')!.text],
    ]).toEqual([
      ['type', name],
      ['arguments', argumentsText],
    ]);
  } finally {
    tree.delete();
    parser.delete();
  }
});

test.each([
  ['type A = union::<u8>::Item;', 'type_identifier'],
  ['type B = std::vec::Vec::<u8>::Item;', 'scoped_type_identifier'],
  ['type C = std::vec::Vec<u8>::Item;', 'scoped_type_identifier'],
])('names the generic prefix of a type as a type in %s', async (source, kind) => {
  await Parser.init();
  const parser = new Parser();
  const language = await Language.load('tree-sitter-rust.wasm');
  parser.setLanguage(language);
  const tree = parser.parse(source)!;
  try {
    expect(tree.rootNode.hasError).toBe(false);
    const type = tree.rootNode.descendantsOfType('generic_type')[0]?.childForFieldName('type');
    expect(type?.type).toBe(kind);
  } finally {
    tree.delete();
    parser.delete();
  }
});
