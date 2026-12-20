---
id: qi-capture
layer: 器
title: 屏幕演示采集
version: 1
status: 可用
checked: 2026-10-11
supports: [shu-capture-and-generation]
use_when: 需要按显式步骤复现并录制屏幕演示时
---
# 屏幕演示采集

先读 [素材选镜与采集方法](../../../../../shu/public/shu-material-selection.md)。用显式步骤复现演示，不把整段录屏直接当成最终节奏。

`node capture.mjs recipe.json NEW_OUTPUT_DIR PLAYWRIGHT_MODULES_DIR`。运行环境需 Playwright；`WORKBENCH_CHROME` 可显式指定浏览器。新目录内输出截图、可选 webm 录屏、SHA-256 清单。旧目录拒绝覆盖，异常留下已完成动作和失败状态。运行结束关闭本次浏览器；不导出用户登录态。

配方示例：
```json
{"url":"http://127.0.0.1:8080/","record":true,"viewport":{"width":1280,"height":720},"steps":[{"action":"click","selector":"button[data-demo]"},{"action":"wait","ms":500},{"action":"screenshot"}]}
```
支持 `click`、`fill`、`wait`、`scroll`、`screenshot`，无任意脚本执行入口。`fill` 的值不写入动作日志，但会出现在网页与录屏中；配方及产物留本期外部工程，勿填写不应拍入画面的凭据。采集本身不代表已验证信息真伪或最终画面质量。

## 证据记录

| 日期 | 期次 | 信号 | 说明 |
|---|---|---|---|
