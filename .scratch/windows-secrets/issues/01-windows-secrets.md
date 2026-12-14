# 用 Windows DPAPI 保护下载代理密码和 dtk API key

Status: done

## 问题

原设置把两个凭据明文保存在 QSettings，dtk 输入框还直接显示内容。

## 范围

按 Windows 当前用户加密，两处共用读写函数。保留原键，首次读取旧字符串时原位迁移，空值删除。解密失败、写入失败均提示。服务地址、账号、连接方式保持原样。

## 验收

- 临时设置验证旧值迁移、重开读取、修改、清空和损坏密文拒读。
- dtk 输入框使用 Password 回显，设置提示与 ADR-0015、ui.md 一致。

## Comments

2026-12-14 · 从 PR #1 按评审意见独立拆出。Crypt32 是 Windows 系统库。非 Windows 仅提供拒绝读写秘密的桩，不提供明文降级。DPAPI 仅保护落盘值，不隔离同一登录用户的进程。

Windows / Qt 6.8.3 / MSVC 2022 构建通过。tst_secretsettings、tst_backendstatus、tst_visualfoundation 均通过。
