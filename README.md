# scoop-base-cones

本仓库维护 30 个 Scoop Cone。每个库的源码、原生胶水、测试和示例位于同一 `src/scoop.*` 目录。根 `Cone.toml` 列出工作区成员。

## 开发

从仓库根运行以下命令。选择与源码配套的已准备 Scoop sysroot，内含系统库、公共 C 头及本目标的原生开发输入。

```sh
scoop pm members
scoop test src/scoop.json --release
scoop pm package -p scoop:scoop.json --list
```

## 第三方输入

`brotli`、`http-tables`、`liburing`、`miniaudio`、`nghttp2`、`num-bigint`、`openssl`、`pcre2`、`publicsuffix`、`text_backend`、`uriparser`、`zlib-ng`、`zstd` 位于 `vendor/`。固定版本、上游源码或数据以及第三方许可随各目录维护。

文本、公共后缀与 HTTP Huffman 表的生成器位于 `scripts/`。HTTP/2 的互操作测试对端和 HPACK 表生成使用 nghttp2。URL 点段处理参考 uriparser 的 BSD 实现。两个上游库都不参与应用链接，HTTP 与 URL 的源码包分别携带采用的 MIT 和 BSD 许可。

跨目标原生库和兼容当前发行布局的构建入口见 [Scoop 构建说明](https://github.com/scoop-lang/scoop/blob/codex/release-components-registry/scripts/README.md)。
