# TODO

**这份文档是什么：** 接下来做什么，以及确实还没定的事。做完的条目不在本文档，在 [FileTree.md](FileTree.md)；机制在 [How.md](How.md)；取舍在 [Why.md](Why.md)。

---

## 使用说明

**勾选规则：**

| 写法 | 含义 |
| --- | --- |
| `- [ ] 📐` | **设计已定**：方案确定到可以直接写代码，代码还没写 |
| `- [ ]` | 未开始（还没设计，或设计还没定） |
| 🧑 | 你提出的想法 |
| 🤖 | 我提出的建议 |

**编号：** 每项有 `T-xx` 编号。讨论时直接说编号，不用重新描述一遍。

**开工前先读 [Collaboration.md](Collaboration.md)。**

---

## 总览

| 区域 | 设计已定 | 未开始 | 合计 |
| --- | --- | --- | --- |
| B 播放与解码 | 3 | 5 | 8 |
| C 曲库 | 8 | 4 | 12 |
| D 播放历史与统计 | 9 | 2 | 11 |
| E 同步与备份 | 10 | 4 | 14 |
| F 智能播放列表（推后到 v0.5+） | 5 | 3 | 8 |
| G 歌词 | 5 | 1 | 6 |
| H UI 与体验 | 2 | 13 | 15 |
| **合计** | **42** | **32** | **74** |

版本归属见 [Roadmap.md](Roadmap.md)。

---

## B. 播放与解码

- [ ] 📐 **T-B08 封面缓存**
  缩略图按需生成并落盘，缓存键 `tracks.fingerprint`，存在应用数据目录下一个固定大小的目录里。
  只针对"当前播放这一首"的封面显示已经有了；曲库网格/列表的缩略图是另一件事，等出现需要缩略图的视图（专辑网格）时一起做。
  → [Why.md](Why.md#371-曲库缩略图缓存)

- [ ] **T-B12 gapless 播放（预解码下一首）**
  v0.5。

- [ ] **T-B13 交叉淡化 0–12 秒可调**
  v0.5。混音在解码线程做。→ [Why.md](Why.md#210-交叉淡化在解码线程做)

- [ ] **T-B14 10 段图形均衡器 + 预设**
  v0.5。界面已经建好（`ui/EqualizerScreen.kt`：十段 16–125 Hz、六个预置、增益 / 音调 / 压限器 / 低音 / 高音，平衡 / 扩展立体声 / 变速 / 单声道，混响六个参数加混合与车载），但参数只存在页面自己的 `remember` 里。缺的是 `core/` 侧的 DSP 图与 JNI；接上之后这一页的 setter 改成调 ViewModel。
  → [AndroidUI.md](AndroidUI.md)

- [ ] 📐 **T-B15 输出模式三档：`Shared` / `Exclusive` / `BitPerfect`**
  `OutputMode` 枚举已扩成三个值（`core/include/mp3/audio_output.h`）。设置项 `audio.output_mode`，枚举，默认 `Shared`，scope `device`。
  `BitPerfect` 协商失败必须报错，不许静默降级；这条是 `open()` 契约，写在头文件注释里。
  → [Why.md](Why.md#211-输出模式三档承诺什么)

- [ ] 📐 **T-B16 不同采样率连播：每次采样率变化就重开流**
  顺序固定为 `stop()` → `close()` → `open()` 新格式 → `start()`，全程由解码线程预填缓冲区，声卡回调不能拿到半截数据。
  只在 `Exclusive` / `BitPerfect` 下有意义；`Shared` 始终一条流，由 OS 重采样。
  跨采样率的边界没有 gapless、也没有交叉淡化，这是有意接受的静默段。
  → [Why.md](Why.md#212-采样率变化就重开流)

- [ ] **T-B17 Android USB DAC 位精确直通**
  默认走 AAudio 原生采样率，能试 bit-perfect 就试，失败静默回落到 `Shared`；DSD 只走 DoP，原生 DSD 不做。
  → [Why.md](Why.md#213-android-的位精确只能尽力而为)

- [ ] **T-B27 设置界面里暴露字体引擎开关**
  默认 FreeType，可切 DirectWrite，切换后提示"重启生效"（平台插件只在启动时读）。
  文案要说明它是**单个字符就 +18 MB** 那类问题的逃生口，不要写成"渲染质量选项"。
  → [Why.md](Why.md#64-windows-用-freetype)

---

## C. 曲库

- [ ] 📐 **T-C01 数据模型定案**
  `tracks` / `artists` / `albums` 规范表 + 保留原始标签字符串；`album_artist` 与 `track_artist` 分开。建表语句见 [DataModel.md](DataModel.md)。
  `artists` / `albums` / `tracks` / `track_files` 都是本机私有的扫描缓存：没有 `uid`、没有 `updated_at`、没有 `deleted_at`。
  → [Why.md](Why.md#31-曲库不同步)、[Why.md](Why.md#323-艺术家与专辑艺术家分开)

- [ ] 📐 **T-C02 文件夹层级浏览：不建 `folders` 表**
  用 `track_files.folder_path` + `file_name` 两列索引，UI 按路径公共前缀分组。不显示空文件夹。
  → [Why.md](Why.md#362-不建-folders-表)

- [ ] 📐 **T-C03 一首曲目对应多个文件（`track_files` 表）**
  一条曲目 → N 个文件行；`present` 标记"上次扫描没见到"，配合 `(size, mtime)` 识别重命名。
  文件丢失 = `tracks.has_local_file = 0`（记录保留）；用户主动删除 = `DELETE tracks` 行。
  → [Why.md](Why.md#311-一首曲目对应多个文件)、[Why.md](Why.md#321-软删除)

- [ ] 📐 **T-C04 扫描策略：剥标签取指纹 + 增量扫描**
  四种容器精确解析（MP3 / FLAC / MP4 / OGG），其余 17 种扩展名退化为整文件头尾。
  设置页提供手动扫描按钮，另加「启动时扫描变更」开关（默认开）。不做文件系统监听。
  → [Why.md](Why.md#310-指纹对音频区间取头尾)、[Why.md](Why.md#44-enumerate-与-ingest-拆开)

- [ ] 📐 **T-C05 扫描增量判断：低精度文件系统用 racy 保护**
  不探测文件系统类型，一律按最坏的 2 秒；每个文件多存一列 `fp_verified_at`。
  算指纹前后各 `stat` 一次，两次结果不一致就放弃这一轮、不写库。
  → [Why.md](Why.md#47-低精度文件系统用-racy-保护)

- [ ] **T-C06 搜索：先用 `LIKE`，不上 FTS5**
  普通表 + `LIKE` + 150 ms 防抖 + 结果上限 200。将来若上 FTS5，用 `unicode61` + 自实现中文二元组分词。
  → [Why.md](Why.md#37-检索用-like-不用-fts5)

- [ ] 📐 **T-C07 跨设备曲目身份：`fingerprint`**
  `SHA-256(音频长度 ‖ 前 256KiB ‖ 后 256KiB)`，对剥掉标签后的音频区间取。
  → [Why.md](Why.md#310-指纹对音频区间取头尾)

- [ ] **T-C08 名称归一化与排序**
  匹配键五步：NFC → 小写 → 去变音符号 → 折空白 → 去开头 `The`；原始标签串保留在 `name` 列。
  英文排序直接用 `ORDER BY name_norm`。
  → [Why.md](Why.md#350-名称归一化只做五步)、[Why.md](Why.md#351-排序键删掉-sort_name)

- [ ] **T-C09 时长存毫秒**
  列名 `duration_ms`。
  → [Why.md](Why.md#317-时长存毫秒)

- [ ] 📐 **T-C10 统计聚合键：`work_key`**
  `work_key = norm(artist) + "\x1f" + norm(title)`；`norm` 做 NFKC 全角转半角 → `casefold()` → 去空白 → 去标点 `[\s\-_·・.,，。、!！?？'"“”‘’()（）\[\]【】]`。
  不带专辑、不剥括号。无标题标签时归为「未识别」，`stats_key` 退回 `fingerprint`、`identified = 0`。
  → [Why.md](Why.md#354-work_key-与-fingerprint-的分工)、[Why.md](Why.md#346-未识别文件计入总量)

- [ ] 📐 🧑 **T-C11 编辑曲目标签**
  设置里提供入口：读出文件内的标签显示，改完写回文件，然后重新读取该曲目信息。
  写的顺序是"写文件 → 更新库"；写之前重新读一次原文件标签；写失败必须报错并保持原文件不动。
  一次编辑只改一个文件，即使这首歌有多个 `track_files` 行。
  要跟着更新的只有 `tracks.file_size` / `file_mtime` 与 `track_files.fp_size` / `fp_mtime` / `fp_verified_at`。
  → [Why.md](Why.md#319-改标签不重算指纹)

- [ ] **T-C12 中文拼音排序键 `pinyin_key`**
  自带 6763 字拼音表，`pinyin_key = "zhou\x00jie\x00lun"`，`ORDER BY pinyin_key` 走覆盖索引。
  多音字按第一读音固定，超出字典按码位兜底。列已在表里（可 NULL），扫描时填值。
  → [Why.md](Why.md#38-pinyin_key-是存储列)

---

## D. 播放历史与听歌统计

- [ ] 📐 **T-D01 播放历史参与同步**
  每条记录带自己的 `uid`，同步按 `uid` 去重；曲目侧用 `track_fingerprint`。
  → [Why.md](Why.md#340-播放记录参与同步)

- [ ] 📐 **T-D02 计数绝不冗余存在 `tracks` 表里**
  `play_count` 永远从播放历史聚合算出。
  → [Why.md](Why.md#312-play_stats-用双主键)

- [ ] 📐 🧑 **T-D03 播放次数阈值设置，默认 50%，判定写入时冻结**
  设置项：听多长时间（按歌曲百分比）才算听了一次。默认 50%。
  `counted` 在写入记录的那一刻判定并存入 `play_history`，之后永不重算；同表还有 `count_threshold`（当时用的阈值）。
  设置项描述必须写「更改阈值不会改变以前的计数」；统计页面不加任何解释文字。
  → [Why.md](Why.md#34-统计阈值写入时冻结)、[Why.md](Why.md#341-counted-不由-end_reason-决定)

- [ ] 📐 🧑 **T-D04 保留实际播放时长，不只记"是否听完"**
  `played_ms` 与 `duration_ms` 两列都要存：「播放次数」= `count(*) WHERE counted = 1`，「总听歌时长」= `sum(played_ms)`（包括跳过的）。
  → [Why.md](Why.md#340-播放记录参与同步)

- [ ] 📐 🧑 **T-D05 播放历史保留时长，默认永久**
  设置项选项：永久（默认）/ 5 年 / 2 年 / 1 年。清理明细之后汇总不缩水。
  → [Why.md](Why.md#363-播放历史默认永久保留)

- [ ] **T-D06 统计口径：不做「只统计本机」开关**
  统计永远是两端合并后的数字。`play_stats` 里本来就有 `device_id`，将来真要加，一个筛选条件就够。
  → [Why.md](Why.md#312-play_stats-用双主键)

- [ ] 📐 🧑 **T-D07 星级评分：独立表 `track_ratings`，同步用新覆盖旧**
  键是 `fingerprint`，`rating` 0–5，0 = 未评分。清除评分写 `rating = 0`，仍然是一次带时间戳的写。
  → [Why.md](Why.md#345-评分用-0-而不是-null-表示未评分)

- [ ] 📐 🧑 **T-D08 统计界面与播放历史视图**
  统计页：常听的艺术家/专辑、本周/本月/今年/全部、首次听某首歌的时间、完整听完率。「听的次数最多」做成一项列表，`HAVING n > 0` 且未识别不参与；总时长与总曲数包含未识别文件。不做「听的时间最长」。
  播放历史页顶部切换两个视图：列表（按 `played_at` 倒序分页，一页 50 条）与日历（按月铺格子，每格显示当天播放次数，可切总时长，点某天展开当天记录）。日历直接查明细，不预先分桶存表。
  排行项可移除：长按（Android）/ 右键（Windows）→「从统计中移除」→ 二次确认，写独立表 `stats_hidden`（键 `stats_key`，含 `restored_at`），读取走视图 `v_stats`。`stats_hidden` 必须先于 `play_stats` 合并。
  → [Why.md](Why.md#347-汇总条目删除是跨设备的)、[Why.md](Why.md#348-时区分桶必须用自定义函数)

- [ ] **T-D09 性能：先不预计算**
  不加物化统计表。
  → [Why.md](Why.md#364-先不预计算统计)

- [ ] 📐 **T-D10 时区：按设备当前本地时区，用 `local_day()` 函数**
  `played_at` 存 UTC 毫秒，查询时才切日/月/年。往 SQLite 注册 `local_day(ms)` 标量函数（`deterministic=True`），用系统时区库做真实转换。
  → [Why.md](Why.md#348-时区分桶必须用自定义函数)

- [ ] 📐 **T-D11 统计表 `play_stats`：主键带 `device_id`**
  主键 `(stats_key, device_id)`，每台设备只写自己那行；列含 `stats_key`、`identified`、`device_id`、`play_count`、`total_played_ms`。
  写入时就累加。补标签之后不做回溯合并。
  → [Why.md](Why.md#312-play_stats-用双主键)、[Why.md](Why.md#346-未识别文件计入总量)

---

## E. 同步与备份

- [ ] 📐 **T-E01 同步字段**
  `updated_at` / `updated_by` / `deleted_at`。没有 `revision`。`deleted_at` 只有 `playlists` / `playlist_items` / `settings` 三张表有。
  → [Why.md](Why.md#322-没有-revision-列)、[Why.md](Why.md#321-软删除)

- [ ] 📐 **T-E02 同步单位是实体，不是行**
  参与同步的实体逐条合并：播放列表、列表条目、播放历史、星级评分、统计。
  排序键用稀疏 `order_key`（间隔 1024），不用连续 `position`；间隔耗尽时本地重排，重排不更新 `updated_at`。
  → [Why.md](Why.md#39-稀疏-order_key)

- [ ] 📐 **T-E03 墓碑 `deleted_at`**
  需要墓碑的是 `playlists` / `playlist_items` / `settings` 三张表。曲库、播放历史、星级评分都没有。
  → [Why.md](Why.md#360-增量拉取看不到删除)

- [ ] 🧑 **T-E04 导出导入备份**
  整库快照存成一个文件，导入时整份覆盖。v0.3。

- [ ] 🧑 **T-E05 增量备份：每项数据带时间戳**
  按 `updated_at` 水位做增量，表结构不用改。`uid` 暂不用 BLOB 替代。
  → [Why.md](Why.md#365-增量备份的体量)

- [ ] 📐 🧑 **T-E06 播放列表自动合并，不弹三选一**
  按 `uid` 两条规则：对端有、本机没有 → 插入；两边都有 → 按 `(updated_at, updated_by)` 取大的整行替换。`deleted_at` 只是普通一列。
  设置仍只有覆盖 / 不覆盖两个选项，判据 `本地.updated_at > 对端.last_sync_at 且 远端.updated_at > 本地.last_sync_at`。
  → [Why.md](Why.md#356-不需要三选一)

- [ ] 📐 🧑 **T-E07 条目墓碑 + 同步结果浮窗**
  浮窗只在确实有变化时弹，只列新增与被移除的曲目，每项带勾选框：取消勾选新增 = 写墓碑，取消勾选被移除 = 清墓碑。
  不做「这次都这样」，也不做列表级同步开关。
  → [Why.md](Why.md#358-勾选框必须落成带时间戳的写)

- [ ] 📐 🧑 **T-E08 同步提示分三级**
  成功·有变化 → 浮窗（用户手动关）；成功·无变化 → Toast「同步完成，无变化」（3 秒）；失败 → 顶部持久横幅 +「重试」。
  Toast 只给手动同步用；后台自动同步无变化时静默，只更新 `sync_state.last_sync_at`。不做常驻状态条。
  → [Why.md](Why.md#357-失败绝不能用-toast)

- [ ] 📐 🧑 **T-E09 同步日志：设置页显示上一次同步的分项报告**
  放在设置里的同步页面。顶部一行摘要，下面可展开分项（设置 / 播放列表 / 评分 / 播放历史，各自成功或失败与收发条数）；失败那行给出错误码并保留「重试」。
  数据结构是 `sync_runs` + `sync_run_items` 两张表，本机专用、不参与同步；`category` 存人能读的分类，按 `id DESC LIMIT 20` 清理。
  → [Why.md](Why.md#343-同步日志分两张表)

- [ ] 📐 🧑 **T-E10 「清除所有播放列表的墓碑」设置 + 二次确认**
  有对端设备时只清 `deleted_at < min(所有设备的 last_sync_at)` 的墓碑；没有任何对端设备时直接全清。
  → [Why.md](Why.md#359-清墓碑必须二次确认)

- [ ] 📐 **T-E11 墓碑自动回收**
  `deleted_at` 早于 90 天、且所有已知设备都已同步过该时间点的墓碑物理删除，三张表都要。
  → [Why.md](Why.md#366-墓碑自动回收)

- [ ] **T-E12 WebDAV 双向同步**
  v0.6。

- [ ] **T-E13 同步冲突的其他已知局限**
  靠系统时钟；顺序无关只靠测试守住；`play_stats` 不需要合并规则。
  → [Why.md](Why.md#355-不用-hlc)、[Why.md](Why.md#361-last-write-wins-的已知局限)

- [ ] 📐 🧑 **T-E14 曲库不同步**
  只同步设置、统计、播放列表、播放历史。`artists` / `albums` / `tracks` / `track_files` / `track_artists` 全部退化为本机私有的扫描缓存。
  连带：`play_history.track_uid` → `track_fingerprint`；`rating` 挪到 `track_ratings`；`playlist_items.ref_uid` 删掉，只留 `ref_fingerprint`。
  → [Why.md](Why.md#31-曲库不同步)、[Why.md](Why.md#33-没有墓碑)

---

## F. 智能播放列表（实现推后到 v0.5+）

> 设计保留，实现排在最后。表结构已为它准备好（`playlists.kind` + `smart_query` 两列），现在删掉将来加回来还要改表。

- [ ] 📐 **T-F01 条件存 JSON 语法树**
  三种逻辑节点 `{"all":[…]}` / `{"any":[…]}` / `{"not":{…}}` 可嵌套，叶子是 `{field, op, value}`。不存 SQL 片段，不发明文本 DSL。
  → [Why.md](Why.md#318-智能列表用-json-白名单)

- [ ] 📐 **T-F02 白名单编译器**
  `field` → 查白名单得到固定 SQL 列名；`op` → 查该字段允许的算子表得到硬编码片段；`value` → 永远作为 `?` 绑定参数。
  限制：嵌套 ≤ 8 层、叶子 ≤ 64 个。
  → [Why.md](Why.md#318-智能列表用-json-白名单)

- [ ] **T-F03 `LIKE` 通配符转义**
  `LIKE ? ESCAPE '\'`。
  → [Why.md](Why.md#367-like-的通配符必须转义)

- [ ] **T-F04 编辑 UI**
  条件行的增删、拖拽排序、嵌套分组。存的是 JSON 数组，增删就是数组 push/remove。

- [ ] **T-F05 版本兼容**
  JSON 带 `"version": 1`。遇到不认识的字段，把整个智能列表标为「需要更新版本」并置为不可用。
  → [Why.md](Why.md#368-智能列表遇到不认识的字段就整体停用)

- [ ] 📐 **T-F06 结果不设上限，全部显示**
  查询不加 `LIMIT`；列表按需游标分页（一次 100 行），只取 id / 标题 / 艺术家 / 时长，其余字段点开再查。排序必须追加 `, t.id ASC` 兜底。
  → [Why.md](Why.md#318-智能列表用-json-白名单)

- [ ] 📐 **T-F07 时间算子必须是 `within_days` 和 `before_days` 两个**
  `added_at` 与 `last_played` 都配这两个算子。不保留 `after_days` / `before` / `after`。
  → [Why.md](Why.md#318-智能列表用-json-白名单)

- [ ] 📐 **T-F08 `is_missing` 的反向映射必须集中在一处并有单测**
  `is_missing` 编译成 `(t.has_local_file = 0)`，`value = true` 绑 `1`。
  → [Why.md](Why.md#369-is_missing-的反向映射)

---

## G. 歌词

- [ ] 📐 **T-G01 解析顺序定案**
  内嵌歌词（总是优先，无论开关如何）→ 同目录同名 `.lrc`（仅当开关打开）→ 显示"暂无歌词"。

- [ ] 📐 **T-G02 设置项文案**
  | 键 | 默认 | 作用域 |
  | --- | --- | --- |
  | `lyrics.external_lrc` | `false` | `shared` |

  标题：**从 .lrc 中获取歌词**；描述：**总是优先获取内嵌歌词**。
  → [Why.md](Why.md#344-歌词不建表)

- [ ] 📐 **T-G03 不建表**
  每次从文件读。
  → [Why.md](Why.md#344-歌词不建表)

- [ ] 📐 🧑 **T-G04 `.lrc` 编码探测：五级回退**
  按顺序探测，第一个严格通过的就采用：BOM → UTF-8 → GB18030 → Shift-JIS → Latin-1（永不失败）。
  → [Why.md](Why.md#344-歌词不建表)

- [ ] **T-G05 内嵌歌词的多种标签**
  ID3v2 的 `USLT` / `SYLT`，FLAC 的 `LYRICS`，MP4 的 `©lyr`，以及 `TXXX:LYRICS` 这类非标准标签。TagLib 不统一处理，得逐个试。

- [ ] 📐 **T-G06 歌词展示形态：全屏页 + 桌面悬浮窗**
  全屏歌词页两端共用一套；Windows 另加可选开关的悬浮窗（置顶、半透明、鼠标穿透可切换）。不做侧栏。
  → [Why.md](Why.md#370-歌词的展示形态)

---

## H. UI 与体验

- [ ] 📐 🧑 **T-H02 双队列 + 插播颜色区分**
  `play_queue.origin` 四值：`user` / `play_next` / `context` / `shuffle`，UI 直接读这个值。
  数据层记四种，界面只给 `play_next` 上色。
  → [Why.md](Why.md#339-origin-四值)

- [ ] 📐 **T-H03 持久化洗牌顺序**
  生成一次随机顺序并保存。重洗时机三层：首次对某列表开启随机、播完一轮（避开刚播完那首）、手动「重新洗牌」按钮。不做"切换列表时重洗"。
  → [Why.md](Why.md#28-洗牌生成一次顺序)

- [ ] **T-H04 UI 信息架构**
  四个入口的容器（手机底部导航 / 桌面左侧侧栏）与"两端同一信息架构"已定，视觉规格已定，剩下的是每个页面装什么内容。

- [ ] **T-H05 Material Design 3 完整主题**
  配色阶、明暗切换、tonal surface 色阶、shape scale 4/8/12/16/28、字号阶梯、间距刻度、动效曲线与时长，写成一份集中规格，两端都从这里取。
  两端各一套实现：Android 用 `androidx.compose.material3`；Windows 用 Qt Quick Controls 的 Material Dense 变体调参对齐。动态取色默认关闭。

- [ ] **T-H06 手机版 UI 布局（Android 主线，Compose）**
  按手机屏幕先设计：底部导航（库/播放/搜索/设置，`NavigationBar`）、大按钮、单手可达、SafeArea 避让状态栏与手势条、横屏与折叠屏的降级方案、`LazyColumn` + `key`。
  桌面版是同构变体：同样四个入口改成左侧常驻侧栏。
  平台集成本身（AAudio、SAF、前台服务、媒体通知、蓝牙按键）不在这里。

- [ ] **T-H07 频谱可视化**
  主界面上的「可视化」按钮已经占位（`EqualizerGlyph`，`onClick` 为空）。缺的是 FFT 与渲染。

- [ ] **T-H08 睡眠定时器**
  **已实现**（`PlaybackViewModel.setSleepTimer`，四档 关闭 / 15 / 30 / 60 分钟，到点 `pause()` 不 `stop()`，用协程倒计时，不记墙钟截止时间）。剩下的是把它接进设置页做持久化。

- [ ] **T-H09 多语言（中/英）**

- [ ] **T-H10 无障碍**
  屏幕阅读器、键盘导航全覆盖。Toast 和浮窗也要能读屏念出来。

- [ ] 🧑 **T-H11 设置页：同步页面**
  同步开关、WebDAV 账号、手动同步按钮，以及上一次同步的分项报告（见 T-E09）。不做主页常驻状态条。

- [ ] **T-H12 Toast / Snackbar 组件（两端各一个）**
  Android 用 Compose Material3 的 `Snackbar`，不要自己画。Windows 的 Qt Quick Controls 没有原生 Toast，需要自己实现或引入组件库（用现成的还是自建，写 UI 时再定）。
  要点：圆角矩形叠在 `Overlay` 上、Material 3 的 `inverse-surface` 配色、避让底部迷你播放条、3 秒自动消失也可上滑关闭、多条排队不重叠、不抢焦点不挡点击。
  两端行为规格一致，实现各写各的。建议与同步结果浮窗共用一套实现。

- [ ] **T-H13 主界面的队列页与歌词页**
  封面上滑 / 下滑的手势已经接上（阈值 64 dp），但队列页和歌词页还没建，两个手势现在都跳到曲库。`HomeScreen` 的 `onOpenQueue` / `onOpenLyrics` 参数已经预留。

- [ ] **T-H14 主界面「添加到播放列表」接真实列表**
  现在菜单里只有一条禁用的「还没有播放列表」（`HomeScreen.kt:389-395`）。播放列表功能本身已经在曲库页做完了（新建 / 删除 / 加曲目），这一处该列出 `nativePlaylists()` 的结果并在选中时把当前曲目加进去。

- [ ] **T-H15 主界面曲名补艺术家与专辑**
  现在只有一行曲名（`headlineSmall`）。参考图在曲名下面还有一行 `艺术家 · 专辑`。数据在 `PlaybackUiState` 里已经有了（迷你条与曲库行都在用）。

- [ ] **T-H16 设置页从占位换成真页面**
  `SettingsScreen` 目前是 `PlaceholderScreen`，只有「设置」标题和一句「曲库扫描、播放与后台播放都已经接上」。缓存、音质、主题开关、关于都还没进去。

---

## 未定

**已经有结论的先写进上面的条目，这里只放确实还没定的。**

- **`.dff`（DSDIFF）格式适配。** 已从 `core/src/decoder.cpp` 的扩展名列表里去掉（FFmpeg 9.1 没有 DSDIFF 解复用器，`libavformat/allformats.c` 里只有 `ff_dsf_demuxer`）。要支持需要自己写解复用器（DSDIFF 结构简单：`FRM8` 容器 + `DSD ` 块 + `PROP`/`SND ` 块，音频是 1-bit DSD 字节流）或找一个第三方实现，再把 `dsd_*` 解码器接上。`.dsf` 目前可用，缺的只是 DSDIFF 这一个容器。

- **Android 端「扫描方式」的第二个实现：SAF 树枚举。** 当前唯一实现是目录遍历（`opendir`/`stat`），对 `/storage/emulated/0` 完全可用（[Architecture.md](Architecture.md) §7）。它覆盖不到两类场景：①用户把音乐放在其它 App 私有目录、或放在 SD 卡上而系统按存储卷隔离；②用户不想授予「所有音频文件」权限，只想给一个目录。这两类都要 `ACTION_OPEN_DOCUMENT_TREE` + `DocumentFile` 树枚举，代价是拿不到 `stat` 时间戳（只有 `lastModified`，且可能为 0）→ 增量判据要退化成"每次读头尾算指纹"。
  **决定：现在不做，但设置项「扫描方式」预留**（`library.scan_method`，`device` 作用域，取值 `direct` / `saf`，默认 `direct`，UI 里先只显示当前值不可切换）。触发条件：有用户报告「我的音乐在 SAF 能选到、但曲库扫不到」。

- **休眠后内存从 130 MB 降到 90 MB 是怎么回事。** 电脑休眠再唤醒后，进程内存先是约 130 MB，随后降到 90 MB，还没查。休眠会触发 Windows 的内存压缩与工作集修剪，也可能只是场景图/纹理重建后没再收缩回去，两种情况对用户的影响完全不同，目前没有数据能区分。测法：让用户自己休眠一次，前后各采样私有工作集。

---

## 建议顺序

按"用户能感知到的价值 ÷ 实现成本"排：

| 优先级 | 项 | 说明 |
| --- | --- | --- |
| 高 | T-D03 播放次数阈值 | 数据已经都在，只差一个设置项和一条查询 |
| 高 | T-E04 导出导入备份 | 是 WebDAV 同步的前置，也防止数据丢失 |
| 高 | T-D05 历史保留时长 | 实现成本低，和阈值一起做 |
| 中 | T-F 智能播放列表 | 依赖曲库成熟 |
| 中 | T-G 歌词 | 依赖解码器和 UI 都稳定 |
| 低 | T-E12 WebDAV 同步 | 复杂度最高 |

前提：先有能用的播放功能和像样的曲库管理。
