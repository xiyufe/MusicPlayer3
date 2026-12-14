## MetaDocs.md

This is a doc of doc.

## Collaboration.md

How to do you job.

## Architecture.md

具体的架构，内容简短精炼。

## Dependencise.md

Inventories of dependencies.

## DataModel.md

数据的结构，内容包括【曲库】、【设置的持久化】、【同步】。

## AndroidUI.md

Android 端的 UI 文档，内容包括 UI 的【风格】、【控件参数】

## WindowsUI.md

Windows 端的 UI 文档，内容包括 UI 的【风格】、【控件参数】

## FileTree.md

源代码树，源代码的结构，哪个文件实现了什么。  
示例：

- apps/
    - android/（Android 端的源代码）
        - file0 [Implementation](./scan.kt "int count、void scan()")、[How](./How.md#扫描器)、[Why](./Why.md#扫描器)
    - windows/
    Windows 端的源代码

- src/

    - file2


## Roadmap.md

路线图，内容简短精炼。

## KnownIssues.md

已知问题。

## Todolist.md

内容：【接下来做什么】、【未定】。

## Why.md 和 How.md

各文档中的“为什么这样实现”和“怎么实现”通过“Markdown 的标题自动锚点”超链接到 `Why.md` 和 `How.md`。

---
【因为】、【原因】、【理由】、【之所以】【为什么/凭什么】、【是/而不是】、【意味着】和【实测】、【真机】、【验证】、【例子】这类话只能出现在 `Why.md` 和 `How.md` 中！

本机的绝对路径只能出现在 `Collaboration.md` 中！

各种时间日期的标记不能出现在任何文档中！

已完成的实现写到 `FileTree.md` 中，然后从 `Todolist.md` 删除！