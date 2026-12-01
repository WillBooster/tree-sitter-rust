import { Language, Parser } from '@willbooster/web-tree-sitter';
import { expect, test } from 'vitest';

await Parser.init();
const language = await Language.load('tree-sitter-rust.wasm');

test.each([
  ["type Object = dyn Send + for<'a> Trait<'a>;", "<'a>", "Trait<'a>"],
  ["fn make() -> impl Send + for<'a> Trait<'a> { Value }", "<'a>", "Trait<'a>"],
  ["type Object = dyn Send + for<'a, 'b> Trait<'a, 'b> + Sync;", "<'a, 'b>", "Trait<'a, 'b>"],
  ["type Object = dyn Send + for<'a> module::Trait<'a>;", "<'a>", "module::Trait<'a>"],
])('exposes a higher-ranked bound after another trait: %s', (source, binder, trait) => {
  const parser = new Parser().setLanguage(language);
  const tree = parser.parse(source)!;
  try {
    expect(tree.rootNode.hasError).toBe(false);
    const bounds = tree.rootNode
      .descendantsOfType('higher_ranked_trait_bound')
      .filter(
        (node) =>
          node.childForFieldName('type_parameters')?.type === 'type_parameters' &&
          node.childForFieldName('type')?.isNamed
      );
    const bound = bounds[0]!;
    expect(bound.parent?.type).toBe('bounded_type');
    expect(
      bounds.flatMap((node) => [
        ['binder', node.childForFieldName('type_parameters')!.text],
        ['trait', node.childForFieldName('type')!.text],
      ])
    ).toEqual([
      ['binder', binder],
      ['trait', trait],
    ]);
  } finally {
    tree.delete();
    parser.delete();
  }
});

test.each(
  ['dyn Send', 'impl Send', 'Send'].flatMap((prefix) =>
    ["'a", "#[allow(unused)] 'a"].map((parameter) => [prefix, parameter] as const)
  )
)('preserves the function binder after %s with %s', (prefix, parameter) => {
  const parser = new Parser().setLanguage(language);
  const tree = parser.parse(`type Object = ${prefix} + for<${parameter}> Fn(&'a str) -> bool;`)!;
  try {
    expect(tree.rootNode.hasError).toBe(false);
    const bounds = tree.rootNode.descendantsOfType('higher_ranked_trait_bound');
    expect(bounds).toHaveLength(1);
    const bound = bounds[0]!;
    expect(bound.parent?.type).toBe('bounded_type');
    expect(bound.childForFieldName('type_parameters')?.text).toBe(`<${parameter}>`);
    const callable = bound.childForFieldName('type');
    expect(callable?.type).toBe('function_type');
    expect(callable?.text).toBe("Fn(&'a str) -> bool");
  } finally {
    tree.delete();
    parser.delete();
  }
});

test('requires a complete higher-ranked bound', () => {
  const parser = new Parser().setLanguage(language);
  try {
    for (const source of ["type Object = dyn Send + for<'a>;", "type Object = dyn Send + for<'a Trait<'a>;"]) {
      const tree = parser.parse(source)!;
      try {
        expect(tree.rootNode.hasError).toBe(true);
      } finally {
        tree.delete();
      }
    }
  } finally {
    parser.delete();
  }
});
