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

test.each(['_', '?Fn()', 'impl Fn()', '(fn())', '~const async Fn()'])(
  'preserves the type on the left of a quantified where predicate: %s',
  (operand) => {
    const parser = new Parser().setLanguage(language);
    const source = `#[cfg(any())] fn check() where for<#[allow(unused)] 'a> ${operand}: Copy {}`;
    const tree = parser.parse(source)!;
    try {
      expect(tree.rootNode.hasError).toBe(false);
      const predicate = tree.rootNode.descendantsOfType('where_predicate')[0];
      expect(predicate?.childForFieldName('left')?.childForFieldName('type')?.text).toBe(operand);
      expect(predicate?.childForFieldName('bounds')?.text).toBe(': Copy');
    } finally {
      tree.delete();
      parser.delete();
    }
  }
);

test('requires a well-formed higher-ranked bound', () => {
  const parser = new Parser().setLanguage(language);
  try {
    for (const source of [
      "type Object = dyn Send + for<'a>;",
      "type Object = dyn Send + for<'a Trait<'a>;",
      "#[cfg(any())] type Object = dyn for<'static: Copy> Fn();",
      "#[cfg(any())] type Object = dyn Send + ((for<#[allow(unused)] 'a> Fn(&'a str)));",
      "#[cfg(any())] fn f() -> impl ((for<#[allow(unused)] 'a> Fn(&'a str))) {}",
      "#[cfg(any())] fn f<T: ((for<#[allow(unused)] 'a> Fn(&'a str)))>() {}",
      "#[cfg(any())] type Object = dyn async for<#[allow(unused)] 'a> Fn(&'a str);",
      "#[cfg(any())] fn f<T: ?for<#[allow(unused)] 'a> Fn(&'a str)>() {}",
    ]) {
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

test.each([
  {
    declarations: "T = Vec<for<'b> fn(&'b u8)>, U = &/** misplaced */ u8",
    attributes: '#[cfg(any())] ',
    hasError: true,
  },
  {
    declarations: '#[cfg(any())] const N: i32 = -/*! misplaced */ 1',
    attributes: '',
    hasError: true,
  },
  {
    declarations: 'const N: usize = { #![allow(unused)] /*! block docs */ 1 }, T = Vec</* ordinary */ u8>',
    attributes: '#[cfg(any())] ',
    hasError: false,
  },
  {
    declarations: 'const N: usize = { let _ = 0; #![allow(unused)] 1 }',
    attributes: '#[cfg(any())] ',
    hasError: true,
  },
  {
    declarations: 'const N: usize = { loop { break /** unowned */ { 1 }; } }',
    attributes: '#[cfg(any())] ',
    hasError: true,
  },
  {
    declarations: 'const N: usize = { loop { break (/** value */ { 1 }); } }',
    attributes: '#[cfg(any())] ',
    hasError: false,
  },
  {
    declarations: 'const N: usize = { return /// unowned\n { 1 }; }',
    attributes: '#[cfg(any())] ',
    hasError: true,
  },
  {
    declarations: 'T = opaque! { //! raw macro docs\n u8 }',
    attributes: '#[cfg(any())] ',
    hasError: false,
  },
])(
  'diagnoses unowned documentation inside binder declarations: $declarations',
  ({ declarations, attributes, hasError }) => {
    const parser = new Parser().setLanguage(language);
    const tree = parser.parse(`${attributes}type Callback = for<${declarations}, 'a> fn(&'a str); fn following() {}`)!;
    try {
      expect(tree.rootNode.hasError).toBe(hasError);
      expect(tree.rootNode.lastNamedChild?.childForFieldName('name')?.text).toBe('following');
    } finally {
      tree.delete();
      parser.delete();
    }
  }
);

test.each([
  ['unsafe extern "C" fn(value: &\'a str, _: u8, ...)', false],
  ['safe /* contextual */ extern "C" fn(u8)', false],
  ['async gen unsafe fn(u8)', false],
  ['fn((u8, u8))', false],
  ['fn(value: (u8, u8))', false],
  ["async fn(&'a str)", true],
  ["const unsafe fn(&'a str)", true],
  ['extern "C" unsafe fn(&\'a str)', true],
  ["unsafe unsafe fn(&'a str)", true],
  ['fn((x, y): (u8, u8))', true],
  ['fn(ref value: u8)', true],
  ['fn(value @ _: u8)', true],
])('parses a bare function pointer signature with an attributed binder: %s', (signature, hasError) => {
  const parser = new Parser().setLanguage(language);
  const tree = parser.parse(`#[cfg(any())] type Callback = for<#[allow(unused)] 'a> ${signature}; fn following() {}`)!;
  try {
    expect(tree.rootNode.hasError).toBe(hasError);
    expect(tree.rootNode.lastNamedChild?.childForFieldName('name')?.text).toBe('following');
  } finally {
    tree.delete();
    parser.delete();
  }
});

test('retains attributes on restricted const defaults in higher-ranked binders', () => {
  const parser = new Parser().setLanguage(language);
  const source = `#[cfg(any())] type Callable = dyn for<const N: usize = /** size */ { 0 }> Fn();
#[cfg(any())] type Pointer = for<const N: i32 = #[allow(unused)] -/** literal */ 1> fn();
#[cfg(any())] type Invalid = for<const N: i32 = #[allow(unused)] 1 + 2> fn();
#[cfg(any())] type Raw = for<const N: i32 = #[allow(unused)] r#_> fn();`;
  const tree = parser.parse(source)!;
  try {
    const aliases = tree.rootNode.descendantsOfType('type_item');
    expect(tree.rootNode.namedChildren.map((item) => item.hasError)).toEqual([false, false, true, true]);
    const defaults = aliases
      .slice(0, 2)
      .map((alias) => alias.descendantsOfType('const_parameter')[0]?.childForFieldName('value'));
    expect(defaults.map((node) => node?.type)).toEqual(['attributed_expression', 'attributed_expression']);
    expect(defaults[0]?.childForFieldName('value')?.text).toBe('{ 0 }');
    expect(
      defaults[1]
        ?.childForFieldName('value')
        ?.descendantsOfType('attributed_expression')
        .map((node) => node.childForFieldName('value')?.text)
    ).toEqual(['1']);
  } finally {
    tree.delete();
    parser.delete();
  }
});

test.each([
  ['break /** unowned */ { 1 }', true],
  ['break /// unowned\n { 1 }', true],
  ['break (/** value */ { 1 })', false],
  ['continue /** unowned */', true],
  ['continue /* ordinary */', false],
])('recognizes documentation ownership in a function pointer signature: %s', (jump, hasError) => {
  const parser = new Parser().setLanguage(language);
  const tree = parser.parse(
    `type Callback = for<#[allow(unused)] 'a> fn(&'a [u8; { loop { ${jump}; } }]); fn following() {}`
  )!;
  try {
    expect(tree.rootNode.hasError).toBe(hasError);
    expect(tree.rootNode.lastNamedChild?.childForFieldName('name')?.text).toBe('following');
  } finally {
    tree.delete();
    parser.delete();
  }
});

test.each(['//! owner\n', '/*! owner */'])('recognizes the leading inner documentation in a signature: %s', (doc) => {
  const parser = new Parser().setLanguage(language);
  try {
    for (const [body, hasError] of [
      [`${doc} let n = 1; n`, false],
      [`let n = 1; ${doc} n`, true],
    ] as const) {
      const tree = parser.parse(
        `#[cfg(any())] type Callback = for<#[allow(unused)] 'a> fn(&'a [u8; { ${body} }]); fn following() {}`
      )!;
      try {
        expect(tree.rootNode.hasError).toBe(hasError);
        expect(tree.rootNode.lastNamedChild?.childForFieldName('name')?.text).toBe('following');
      } finally {
        tree.delete();
      }
    }
  } finally {
    parser.delete();
  }
});
