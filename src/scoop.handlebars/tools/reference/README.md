# Handlebars 参考语料

`package-lock.json` 固定 Handlebars.js 4.7.10，生产库没有 JavaScript 依赖。

`generate.mjs` 声明行为输入，在独立参考实例中编译、渲染，写出 `conformance/cases.json`。用例包含值/真值、路径、普通和块 helpers、子表达式、数据、别名、partials、layout、raw、空白与错误条件。生成过程不读取 Scoop 实现。

```sh
npm ci --ignore-scripts
node --check generate.mjs
node generate.mjs --check
```

新增输入后运行 `npm run generate`，再从仓库根执行 `scoop fmt .`、`scoop check . --tests --release` 与 `scoop test . --release`。输出差异应修复引擎或核对跨语言输入合同，不应手工把当前 Scoop 输出写成期望。

JSON 语料只保存可移植数据；Scoop 函数、decorator、logger、programmatic partial 和异常身份由原生 Cone 测试覆盖。参考中的 `echo` 显式忽略 JavaScript 隐式追加的 options 参数，使其与 Scoop 的位置参数数组合同一致。
