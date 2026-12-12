import Handlebars from 'handlebars';
import { readFileSync, writeFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';

// These are behavioral inputs, not examples generated from the Scoop implementation.
const cases = [];
const helpers = {
  echo: (...args) => args.length > 1 ? args[0] : undefined,
  concat: (...args) => args.slice(0, -1).map(value => value == null ? '' : String(value)).join(''),
  equal: (left, right) => left === right,
  raw: function(options) { return options.fn(this); },
  twice: function(options) { return options.fn(this) + options.fn(this); },
  choose: function(value, options) { return value ? options.fn(value) : options.inverse(this); },
  safe: value => new Handlebars.SafeString(String(value)),
};

function add(group, name, source, context = {}, partials = {}, options = {}, data = {}) {
  const engine = Handlebars.create();
  engine.registerHelper(helpers);
  engine.registerPartial(partials);
  const entry = {group, name, source, context, partials, options, data};
  try {
    entry.output = engine.compile(source, options)(context, {data});
  } catch (error) {
    entry.error = true;
    entry.referenceError = error.message.split('\n')[0];
  }
  cases.push(entry);
}

const values = [null, false, true, 0, -1, 2.5, '', 'Ada', '<>&"\'`=', [], [0, false, 'x'], {}, {x: 'nested'}];
const forms = [
  '{{v}}', '{{this.v}}', '{{./v}}', '{{[v]}}', '{{{v}}}', '{{&v}}', '{{echo v}}',
  '{{#if v}}yes{{else}}no{{/if}}', '{{#if v includeZero=true}}yes{{else}}no{{/if}}',
  '{{#unless v}}yes{{else}}no{{/unless}}', '{{#with v}}{{this}}/{{../title}}{{else}}no{{/with}}',
  '{{#v}}{{this}}/{{../title}}{{else}}no{{/v}}', '{{^v}}empty{{else}}{{this}}{{/v}}',
  '{{#each v}}{{@key}}:{{@index}}:{{@first}}:{{@last}}={{this}};{{else}}empty{{/each}}',
  '{{v.x}}', '{{lookup v "x"}}', '{{#if (lookup v "x")}}found{{else}}missing{{/if}}',
];
for (let i = -1; i < values.length; i++) {
  const context = i < 0 ? {title: 'root'} : {v: values[i], title: 'root'};
  forms.forEach((source, j) => add('values', `value ${i} form ${j}`, source, context));
}
for (const value of values) add('values', `root ${JSON.stringify(value)}`, '{{this}}|{{.}}|{{#if this}}Y{{else}}N{{/if}}', value);
for (const number of [1, -0, 1.2, 1e-7, 1e-6, 1e20, 1e21, 1.2345678901234567, -1e30, 9007199254740991])
  add('values', `number ${number}`, '{{v}}', {v: number});

const pathContext = {name: 'root', user: {name: 'Ada', 'first name': 'Ada Lovelace', 'a.b': 'dot', 'a/b': 'slash'},
  list: ['a', 'b'], 'a.b': 'literal', '': 'empty', this: 'named-this', true: 'truth', false: 'falsehood',
  null: 'nil', undefined: 'missing-key', 42: 'answer', '雪': '中文', '@': 'at', '<': 'lt'};
for (const path of ['user.name', 'user/name', 'user.[first name]', 'user.[a.b]', 'user.[a/b]', 'list.0',
  'list.[1]', 'list.length', '[a.b]', '[]', '[this]', 'this.name', './name', 'this/name', '[雪]', '雪',
  '"name"', "'name'", 'true', 'false', 'null', 'undefined', '42', '[@]', '[<]', '@root.user.name',
  'user.missing.name', '../name']) add('paths', path, `{{${path}}}`, pathContext);
for (const path of ['name', '../name', '../../name', '@root.name', './name', 'this.name']) {
  add('paths', `nested ${path}`, `{{#with user}}{{#with name}}{{${path}}}{{/with}}{{/with}}`, pathContext);
  add('paths', `compat ${path}`, `{{#with user}}{{${path}}}{{/with}}`, pathContext, {}, {compat: true});
}
add('paths', 'bracket escape', '{{[a\\]b]}}/{{[a\\\\b]}}', {'a]b': 'close', 'a\\b': 'slash'});
add('paths', 'unicode paths', '{{用户.姓名}} {{emoji}}', {用户: {姓名: '雪'}, emoji: '😀'});
add('paths', 'data frame', '{{@site}}/{{@root.name}}', {name: 'Ada'}, {}, {}, {site: 'test'});

for (const literal of ['true', 'false', 'null', 'undefined', '0', '-42', '2.5', '"quoted"', "'single'",
  '"with space"', '"a\\nb"', '"a\\\"b"', "'a\\'b'", '"}}"', '"("', '"[x]"'])
  add('helpers', `literal ${literal}`, `{{echo ${literal}}}`);
add('helpers', 'nested subexpressions', '{{concat (echo name) ":" (concat (lookup user "name") "/" true)}}', pathContext);
add('helpers', 'lookup dynamic with', '{{#with (lookup this key)}}{{name}}{{/with}}', {key: 'user', user: {name: 'Ada'}});
add('helpers', 'safe result', '{{safe html}}/{{echo html}}', {html: '<b>Hi</b>'});
add('helpers', 'helper priority', '{{echo}}/{{this.echo}}', {echo: 'data'});
add('helpers', 'block result', '{{#twice}}{{name}}{{/twice}}', pathContext);
add('helpers', 'subexpression missing', '{{echo (noSuchHelper)}}');
add('helpers', 'missing explicit', '{{noSuchHelper 1}}');
add('helpers', 'hash missing helper', '{{noSuchHelper a=1}}');
add('helpers', 'hash without args', '{{echo suffix="x"}}');

const nested = {name: 'root', groups: [{name: 'A', items: ['x', 'y']}, {name: 'B', items: ['z']}]};
for (const source of [
  '{{#each groups}}{{#each items}}{{../../name}}/{{../name}}/{{this}}/{{@../index}}/{{@index}};{{/each}}{{/each}}',
  '{{#each groups as |g gi|}}{{#each g.items as |v vi|}}{{g.name}}/{{gi}}/{{v}}/{{vi}};{{/each}}{{/each}}',
  '{{#each groups as |g|}}{{#with g.name as |g|}}{{g}}{{/with}}/{{g.name}};{{/each}}',
  '{{#each groups as |echo|}}{{echo.name}}/{{echo}}{{/each}}',
  '{{#with name}}{{#with this}}{{../name}}/{{this}}{{/with}}{{/with}}',
  '{{#each groups}}{{#if items}}{{../name}}/{{name}};{{/if}}{{/each}}',
  '{{#if missing}}a{{else if name}}b{{else unless other}}c{{else}}d{{/if}}',
  '{{#if missing}}a{{else unless name}}b{{else if groups}}c{{else}}d{{/if}}',
  '{{#choose groups}}{{#each this}}{{name}}{{/each}}{{else}}no{{/choose}}',
]) add('blocks', source, source, nested);

for (const newline of ['\n', '\r\n']) for (const indent of ['', ' ', '\t', '  \t']) {
  for (const truth of [true, false]) {
    const context = {v: truth, name: 'Ada'};
    const sources = [
      `before${newline}${indent}{{#if v}}${newline}${indent}yes${newline}${indent}{{else}}${newline}no${newline}${indent}{{/if}}${newline}after`,
      `${indent}{{! comment}}${newline}${indent}{{name}}${newline}`,
      `${indent}{{!-- long${newline}comment --}}${newline}after`,
      `${indent}{{#if v}}${newline}yes${newline}${indent}{{/if}}`,
      `a ${newline} {{~#if v~}} ${newline} b ${newline} {{~else~}} ${newline} c ${newline} {{~/if~}} ${newline} d`,
      `{{#if v}}{{name}}{{else}}X{{/if}}`,
      `before${newline}${indent}{{> row}}${newline}after`,
    ];
    sources.forEach((source, i) => add('whitespace', `${JSON.stringify(newline)} ${JSON.stringify(indent)} ${truth} ${i}`,
      source, context, {row: 'a\nb\n'}));
  }
}
for (const left of ['', ' ', '\n ', '\t\r\n']) for (const right of ['', ' ', '\n ', '\t\r\n']) {
  for (const strip of ['{{v}}', '{{~v}}', '{{v~}}', '{{~v~}}'])
    add('whitespace', `strip ${JSON.stringify([left, right, strip])}`, 'a' + left + strip + right + 'b', {v: 'X'});
}
for (let count = 1; count <= 5; count++) for (const syntax of ['{{v}}', '{{{v}}}', '{{!comment}}'])
  add('whitespace', `escape ${count} ${syntax}`, '\\'.repeat(count) + syntax + '{{v}}', {v: 'X'});
for (const source of ['  {{#if true}}\nX\n  {{/if}}\n', ' {{!c}}\nX', '  {{> row}}\n'])
  add('whitespace', `ignore standalone ${source}`, source, {}, {row: 'a\nb\n'}, {ignoreStandalone: true});
add('whitespace', 'prevent indent', '  {{> row}}\n', {}, {row: 'a\nb\n'}, {preventIndent: true});

const partials = {p: '{{name}}/{{role}}/{{../name}}/{{@root.name}}', row: '[{{this}}:{{@index}}]',
  layout: '<{{> @partial-block}}>', frame: '{{#with child}}{{> @partial-block}}{{/with}}',
  slots: '{{> title}}|{{> @partial-block}}', node: '{{name}}{{#each children}}{{> node}}{{/each}}'};
for (const source of ['{{> p}}', '{{> p user}}', '{{> p user role="admin"}}', '{{> "p"}}', '{{> (lookup this "partial")}}',
  '{{#each list}}{{> row}}{{/each}}', '{{#> layout}}{{name}}{{/layout}}', '{{#> missing}}{{name}}{{/missing}}',
  '{{#> frame}}{{name}}/{{../name}}{{/frame}}', '{{#> slots}}{{#*inline "title"}}Title{{/inline}}{{name}}{{/slots}}',
  '{{#*inline "p"}}local{{/inline}}{{> p}}', '{{> p}}{{#*inline "p"}}hoisted{{/inline}}',
  '{{#if true}}{{#*inline "p"}}inner{{/inline}}{{> p}}{{/if}}|{{> p}}',
  '{{#> layout}}{{#> layout}}X{{/layout}}{{/layout}}', '{{> node tree}}']) {
  add('partials', source, source, {...nested, role: 'root-role', user: {name: 'Ada'}, partial: 'p', list: ['a', 'b'],
    child: {name: 'child'}, tree: {name: 'a', children: [{name: 'b', children: [{name: 'c'}]}]}}, partials);
}
for (const source of ['{{> p}}', '{{> p role="guest"}}', '{{> p user}}', '{{> p user role="guest"}}'])
  add('partials', `explicit context ${source}`, source, {name: 'root', user: {name: 'Ada'}}, partials, {explicitPartialContext: true});
add('partials', 'hash primitive context', '{{> p value role="guest"}}', {value: 'abc'}, {p: '{{0}}/{{1}}/{{role}}'});
add('partials', 'missing dynamic', '{{> (lookup this "partial")}}', {partial: 'absent'});
add('partials', 'dynamic data path', '{{> (echo partial)}}', {partial: 'p', name: 'Ada'}, partials);
add('partials', 'inline empty block', '{{#*inline "x"}}{{/inline}}a{{> x}}b');

for (const source of ['{{{{raw}}}}{{name}}{{{{/raw}}}}', '{{{{raw}}}}<{{#if x}}>{{else}}<{{/if}}>{{{{/raw}}}}',
  '  {{{{raw}}}}\n  {{name}}\n  {{{{/raw}}}}\nend', '{{{{raw}}}}a{{{{raw}}}}b{{{{/raw}}}}c{{{{/raw}}}}',
  '{{{{raw}}}}a{{{{other}}}}b{{{{/other}}}}c{{{{/raw}}}}']) add('raw', source, source, pathContext);

for (const source of ['{{missing}}', '{{missing.x}}', '{{#if missing}}Y{{else}}N{{/if}}', '{{#unless missing}}Y{{/unless}}',
  '{{#with missing}}{{x}}{{/with}}', '{{echo missing}}', '{{echo (lookup this "missing")}}', '{{this.missing}}',
  '{{present.missing}}', '{{#each present}}{{../missing}}{{/each}}'])
  add('strict', source, source, {present: {}}, {}, {strict: true});
add('strict', 'known helper', '{{echo name}}', pathContext, {}, {knownHelpersOnly: true, knownHelpers: {echo: true}});
add('strict', 'unknown helper', '{{echo name}}', pathContext, {}, {knownHelpersOnly: true});
add('strict', 'known only data', '{{echo}}', {echo: 'data'}, {}, {knownHelpersOnly: true});
add('strict', 'known only missing', '{{absent}}', {}, {}, {knownHelpersOnly: true});

for (const source of ['{{', '{{foo', '{{foo "unterminated}}', '{{!--comment}}', '{{#if true}}', '{{/if}}', '{{else}}',
  '{{#if true}}{{/unless}}', '{{foo key=}}', '{{foo a=1 b}}', '{{foo (bar}}', '{{foo [broken}}', '{{foo.this}}',
  '{{../@index}}', '{{#if true as ||}}{{/if}}', '{{> p a b}}', '{{(echo "x")}}', '{{foo.}}', '{{#> layout}}{{else}}{{/layout}}',
  '{{{{raw}}}}no close', '{{{{raw}}}}x{{{{/other}}}}']) add('errors', source, source);

for (let code = 33; code <= 126; code++) {
  const name = 'a' + String.fromCharCode(code) + 'b';
  const bracket = name.replaceAll('\\', '\\\\').replaceAll(']', '\\]');
  add('paths', `identifier character ${code}`, `{{${name}}}`, {[name]: 'value'});
  add('paths', `bracket character ${code}`, `{{[${bracket}]}}`, {[name]: 'value'});
}
for (const quote of ['"', "'"]) for (let count = 1; count <= 6; count++) {
  add('helpers', `trailing slashes ${quote} ${count}`, '{{echo ' + quote + 'a' + '\\'.repeat(count) + quote + '}}');
  add('helpers', `embedded quote ${quote} ${count}`, '{{echo ' + quote + 'a' + '\\'.repeat(count) + quote + 'b' + quote + '}}');
}
for (const source of ['a \n{{~{html}~}} \nb', 'a \n{{{html}}} \nb', '{{{~html~}}}',
  '{{~{html}}}', '{{{html}~}}', '{{~& html~}}']) add('whitespace', source, source, {html: '<b>'});
for (const space of ['\r', '\t', '\u00a0', '\u2028', '\u2003'])
  add('whitespace', `else space ${JSON.stringify(space)}`, `{{#if false}}no{{else${space}if true}}yes{{/if}}`);
for (const source of [
  '{{#with user}}{{#*inline "p"}}{{name}}/{{../name}}{{/inline}}{{> p}}{{/with}}',
  '{{#*inline "p"}}{{name}}/{{../name}}{{/inline}}{{> p user}}',
  '{{#each users as |alias|}}{{> p}}{{/each}}',
  '{{#with user}}{{#*inline "p"}}{{name}}/{{../name}}{{/inline}}{{> p other}}{{/with}}',
]) add('partials', source, source, {name: 'ROOT', user: {name: 'U', other: {name: 'O'}}, users: [{name: 'A'}]}, {p: '{{alias.name}}/{{../name}}'});
for (const source of ['{{> p user}}', '{{#with user}}{{> p}}{{/with}}'])
  add('partials', `compat ${source}`, source, {name: 'ROOT', user: {name: 'U'}}, {p: '{{name}}/{{../name}}'}, {compat: true});

add('partials', 'partial block data frames', '{{#each rows}}{{#> layout}}C={{@index}}/{{@../index}}/{{@../../index}};{{/layout}}{{/each}}',
  {rows: ['a', 'b']}, {layout: 'L={{@index}}/{{@../index}}/{{@../../index}};B={{> @partial-block}}'});
add('partials', 'fallback data frames', '{{#each rows}}{{#> absent}}{{@index}}/{{@../index}}/{{@../../index}};{{/absent}}{{/each}}', {rows: ['a', 'b']});
add('helpers', 'positive numeric overflow', '{{echo ' + '9'.repeat(400) + '}}');
add('helpers', 'negative numeric overflow', '{{echo -' + '9'.repeat(400) + '}}');

const result = JSON.stringify({reference: `handlebars@${Handlebars.VERSION}`, cases}, null, 2) + '\n';
const destination = fileURLToPath(new URL('../../conformance/cases.json', import.meta.url));
if (process.argv.includes('--check')) {
  if (readFileSync(destination, 'utf8') !== result) throw new Error('Reference corpus needs regeneration');
} else writeFileSync(destination, result);
console.log(`${cases.length} cases from handlebars@${Handlebars.VERSION}`);
