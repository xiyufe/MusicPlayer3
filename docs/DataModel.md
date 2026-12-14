# 数据模型

曲库、播放列表、设置的持久化结构，以及为「Windows ↔ Android 同步」预留的设计。

---

## 0. 先说结论：同步需要哪些字段

| 字段 | 作用 |
| --- | --- |
| `updated_at` | 判断"谁更新"，合并时的新旧依据 |
| `updated_by` | 设备 ID，时间戳打平时的裁决者 |
| `deleted_at` | **墓碑**：记录"某条被删了"。缺它则删除无法传播，同步会把删掉的东西复活 |

`deleted_at` 只有三张表有：`playlists`、`playlist_items`、`settings`。`play_history`、`track_ratings`、`play_stats`、`stats_hidden` 都没有，它们不做跨设备删除（§2.10、§2.14）。没有 `revision`，合并只用 `(updated_at, updated_by)`；墓碑在 90 天后物理删除（§7）。见 [Why §3.21](Why.md#321-软删除)、[Why §3.22](Why.md#322-没有-revision-列)。

导出导入备份不用上面任何字段，整份快照直接覆盖。这些字段全部为 WebDAV 双向合并服务。

两个额外字段：

| 字段 | 作用 |
| --- | --- |
| `fingerprint` | 曲目的**跨设备稳定标识**，见 §4 |
| `work_key` | 统计聚合键，见 §4.6 |

### 0.1 同步的范围：曲库不同步

| 同步 | 不同步 |
| --- | --- |
| 播放列表、列表条目 | 艺术家、专辑、曲目、文件 |
| 设置（`shared` 作用域） | 设置（`device` 作用域）、播放队列 |
| 播放历史 | 搜索用的归一化列 |
| 星级评分 | 同步水位与同步日志 |
| 统计 | |

两端仍能对齐，靠的是两个**纯算法算出来的值**，不是存下来的数据：

| 值 | 怎么来 | 用途 |
| --- | --- | --- |
| `fingerprint` | 两端对同一段音频算出同一个值 | 文件身份：播放列表定位、评分对上号、播放历史回指曲目 |
| `work_key` | 两端对同一组标签算出同一个值 | 统计聚合：播放次数、总时长 |

曲库表因此没有 `updated_at` / `updated_by` / `deleted_at`，用户删歌就是物理 `DELETE`。见 [Why §3.1](Why.md#31-曲库不同步)、[Why §3.3](Why.md#33-没有墓碑)。

---

## 1. 三条通用规则

**规则一：同步的单位是「实体」，不是「行」。**
`playlists`、`playlist_items`、`settings`、`play_history`、`track_ratings`、`play_stats` 是实体，各有自己的 `uid` 或稳定键和同步字段，**逐条合并**。其中 `playlists` / `playlist_items` / `settings` 带 `deleted_at`，其余不带。

**曲库表（`artists` / `albums` / `tracks` / `track_files` / `track_artists` / `tracks_search`）不参与同步**（§0.1），既没有 `uid` 也没有同步字段，互相之间是普通外键关系。

**`playlist_items` 是逐条同步的实体**，不是"关系表，随列表整体替换"——整体替换做不了按条目删除的传播，也无法只拒绝同步进来的某一首歌。

**`order_key` 用稀疏整数（间隔 1024）**，见 [Why §3.9](Why.md#39-稀疏-order_key)。**重排不得更新 `updated_at`。**

**规则二：所有时间戳都是 Unix 毫秒（`INTEGER`）。**
不用 SQLite 的 `DATETIME` 文本，不用 ISO 8601 字符串。

**规则三：曲库表用自增 `INTEGER PRIMARY KEY` 作主键；同步实体额外有一个跨设备的稳定标识。**
同步实体带 `uid TEXT UNIQUE`（UUID），播放历史用 `uid`、评分用 `fingerprint`、统计用 `(stats_key, device_id)`、播放列表条目用 `uid` 并按 `ref_fingerprint` 去重。同步只认这些键。

---

## 2. 建表语句

### 2.1 元信息与设备

```sql
-- 键值元信息：schema 版本、本机设备 ID 等
CREATE TABLE meta (
    key   TEXT PRIMARY KEY,
    value TEXT NOT NULL
);
-- 'schema_version' -> '1'
-- 'device_id'      -> 本机 UUID，首次启动时生成并永久保存

-- 曾经同步过的对端设备。这张表不同步（见 §8）：last_sync_at / last_error 是
-- 本机视角下的观测值，同步出去只会互相覆盖
CREATE TABLE devices (
    device_id    TEXT PRIMARY KEY,   -- UUID
    name         TEXT NOT NULL,      -- "xiyufe 的 PC"
    platform     TEXT NOT NULL,      -- 'windows' | 'android'
    last_sync_at INTEGER,            -- Unix ms，本机观测到的"该设备上次同步成功"的时间
    last_error   TEXT                -- 该设备上次失败的错误，成功时清空
);
```

### 2.2 艺术家

```sql
CREATE TABLE artists (
    id         INTEGER PRIMARY KEY,
    name       TEXT    NOT NULL,          -- 显示名，来自标签，保留原始大小写
    name_norm  TEXT    NOT NULL,          -- 归一化后的匹配键，见 §3
    pinyin_key TEXT                       -- 拼音排序键，见 §3.2。v0.3 起填充
);

-- 归一化名唯一：
CREATE UNIQUE INDEX idx_artists_norm ON artists(name_norm);

-- 拼音序，走覆盖索引
CREATE INDEX idx_artists_pinyin ON artists(pinyin_key)
    WHERE pinyin_key IS NOT NULL;
```

没有 `uid`、没有同步字段：曲库不同步（§0.1），这张表纯粹是本机的扫描缓存。

**没有 `sort_name` 列。** 排序直接用 `ORDER BY name_norm`，中文用 `pinyin_key`（§3.2）。见 [Why §3.51](Why.md#351-排序键删掉-sort_name)。

### 2.3 专辑

```sql
CREATE TABLE albums (
    id              INTEGER PRIMARY KEY,
    title           TEXT    NOT NULL,
    title_norm      TEXT    NOT NULL,
    album_artist_id INTEGER REFERENCES artists(id) ON DELETE SET NULL,
    year            INTEGER,
    release_type    TEXT,   -- 'album' | 'single' | 'ep' | 'compilation' | 'live'
    pinyin_key      TEXT    -- 拼音排序键，见 §3.2。v0.3 起填充
);

-- 同一专辑艺术家下的同名专辑视为同一张
CREATE UNIQUE INDEX idx_albums_norm
    ON albums(title_norm, IFNULL(album_artist_id, -1));

CREATE INDEX idx_albums_pinyin ON albums(pinyin_key)
    WHERE pinyin_key IS NOT NULL;
```

同样不带同步字段。

`album_artist_id` 与曲目的 `track_artists` 是两套东西：**专辑艺术家**是整张专辑的署名，**曲目艺术家**是这首歌的演唱者。见 [Why §3.23](Why.md#323-艺术家与专辑艺术家分开)。

### 2.4 曲目

```sql
CREATE TABLE tracks (
    id          INTEGER PRIMARY KEY,
    -- 曲目身份指纹 = 创建这条曲目时那个文件的指纹。一旦建立就不再改变，
    -- 即使本机所有文件都消失、或后来扫到另一个拷贝。见 §2.5 与 §4。
    fingerprint TEXT    NOT NULL UNIQUE,

    -- 统计聚合键 = 归一化(艺术家) + 归一化(标题)，见 §4.6。
    -- 可为 NULL：没有标题标签的文件在统计中的标记为“未识别”
    work_key    TEXT,

    album_id    INTEGER REFERENCES albums(id) ON DELETE SET NULL,

    -- 主艺术家：track_artists 里 role='main' 且 position 最小的那一位，冗余在此
    -- 用途一：列表页只显示主艺术家时省掉两跳 JOIN
    -- 用途二：work_key 的艺术家部分取它，得到稳定且两端一致的值（见 §4.6）
    primary_artist_id INTEGER REFERENCES artists(id) ON DELETE SET NULL,

    title       TEXT    NOT NULL,
    title_norm  TEXT    NOT NULL,
    track_no    INTEGER,
    disc_no     INTEGER,
    duration_ms INTEGER NOT NULL,         -- 见 §5
    year        INTEGER,
    genre       TEXT,

    -- 音频属性。同一 fingerprint ⇒ 音频数据逐字节相同，所以这些属性属于曲目而非文件
    codec       TEXT,                     -- 'flac' | 'mp3' | 'aac' ...
    sample_rate INTEGER,
    channels    INTEGER,
    bitrate     INTEGER,                  -- 平均码率 bps

    -- 派生列：本机是否存在至少一个 present = 1 的 track_files 行。每次扫描结束时统一刷新。
    -- 它与文件列表是冗余的，但让"缺文件"的查询不必每次都走子查询。
    has_local_file INTEGER NOT NULL DEFAULT 0,

    added_at    INTEGER NOT NULL          -- 首次入库时间
);

CREATE INDEX idx_tracks_album   ON tracks(album_id);
CREATE INDEX idx_tracks_artist  ON tracks(primary_artist_id);
CREATE INDEX idx_tracks_added   ON tracks(added_at DESC);
CREATE INDEX idx_tracks_missing ON tracks(has_local_file);
CREATE INDEX idx_tracks_workkey ON tracks(work_key) WHERE work_key IS NOT NULL;
```

**`rating` 不在这里。** 它搬去了 §2.14 的 `track_ratings`：评分跨设备同步、曲库不同步，评分以指纹为键独立存在。

**三个键各管一件事，不要合并。** `id` 是行身份，`fingerprint` 是内容身份，`work_key` 是统计口径。见 [Why §3.24](Why.md#324-三个键各管一件事)。

**没有 `raw_title` / `raw_artist` / `raw_album`。** 见 [Why §3.25](Why.md#325-不存-raw_title-等原文列)。

**没有 `deleted_at`。** 用户删歌就是 `DELETE` 这一行（连带级联删掉 `track_files` 与 `track_artists`）。曲库不参与同步，不需要墓碑。

**`tracks` 表里没有 `file_path`。** 文件路径搬去了 §2.5 的 `track_files` 表。

**`codec` / `sample_rate` / `channels` / `bitrate` 留在曲目上。** 见 [Why §3.26](Why.md#326-音频属性留在曲目上)。

**文件丢失不是删除。** 用 `has_local_file = 0` 表达，不用删除或墓碑。见 [Why §3.11](Why.md#311-一首曲目对应多个文件)。

### 2.5 文件（一首曲目可以对应多个文件）

```sql
CREATE TABLE track_files (
    id          INTEGER PRIMARY KEY,
    track_id    INTEGER NOT NULL REFERENCES tracks(id) ON DELETE CASCADE,

    file_path   TEXT    NOT NULL UNIQUE,  -- 绝对路径，本机唯一
    folder_path TEXT    NOT NULL,         -- 所在目录，供"按目录浏览"直接索引
    file_name   TEXT    NOT NULL,         -- 含扩展名，排序与显示用

    file_size   INTEGER NOT NULL,         -- 重命名检测与"内容是否变化"的判据
    file_mtime  INTEGER NOT NULL,

    present     INTEGER NOT NULL DEFAULT 1,  -- 0 = 上次扫描没见到（可能被删，也可能被移走）
    added_at    INTEGER NOT NULL,

    -- 这三列只服务于"低精度文件系统上的增量判断"，见下方小节
    fp_size         INTEGER,   -- 算 fingerprint 时的文件大小
    fp_mtime        INTEGER,   -- 算 fingerprint 时的 mtime
    fp_verified_at  INTEGER    -- 这次指纹计算结果被确认可信的时刻
);

CREATE INDEX idx_files_track  ON track_files(track_id);
CREATE INDEX idx_files_folder ON track_files(folder_path, file_name) WHERE present = 1;
CREATE INDEX idx_files_absent ON track_files(file_size, file_mtime)    WHERE present = 0;
```

**文件单独一张表。** 用户完全可能把同一首歌同时放在两个目录里。见 [Why §3.11](Why.md#311-一首曲目对应多个文件)。

**`present` 是布尔量，不是墓碑。** 文件表区分"用户删了这个文件"和"这次扫描没看到"，两者在文件层面等价，路径也不跨设备同步，一个布尔量足够。持久化它的用途：下一次扫描拿 `(file_size, file_mtime)` 与 `present = 0` 的行比对，把**重命名**认出来，不当成"删了一个、新增一个"。

**重命名的识别顺序（扫描器对每个文件做的事）：**

```text
1. 这个路径已经在库里？
     是 → 更新 size/mtime，present = 1，完事
2. 有没有 present = 0 且 (size, mtime) 完全相同的行？
     有 → 认作重命名：改路径，present = 1，不新增行
3. 按 fingerprint 找曲目
     找到 → 挂上去（可能是另一份拷贝）
     没找到 → 新建曲目
4. 插入或更新 track_files 行
```

**第 2 步必须排在第 4 步之前。** 见 [Why §3.27](Why.md#327-重命名识别在-upsert-之前)。

**`tracks.fingerprint` 与文件指纹分开。** 见 [Why §3.28](Why.md#328-指纹在曲目上不在文件上)。

**已知局限：同一首歌的两个拷贝如果内容不完全相同（比如一份是 320kbps、一份是 V0），指纹不同，会被当成两首曲目。** 这是 §4 已声明的取舍，跨编码识别需要声学指纹。不过统计不会因此断掉——它们的 `work_key` 相同，见 §4.6。

**`file_path` 是 `NOT NULL`，但曲目可以没有文件。** 同步来一份播放列表，其中某首歌本机没有，对应的 `tracks` 行存在且 `has_local_file = 0`、`track_files` 里没有任何行。条目必须保留——丢掉它等于同步会破坏数据。

#### 低精度文件系统上的增量判断

不探测文件系统类型，一律按最坏情况（FAT32 的 2 秒粒度）处理。判据：

```text
可疑  ⇔  (已存 mtime + 2000ms > fp_verified_at)
      且  (已存 mtime <= 本次扫描时刻)

fp_verified_at = max(本次扫描开始时刻, 该文件当时的 mtime)
```

第二个条件不能省：mtime 在未来的文件会让条件恒真，每轮扫描都重算。另需算指纹前后各 `stat` 一次，两次结果不一致就放弃这一轮、不写库。

> 别和 §2.8.1.1 那张表混起来：这里说的是 mtime 粒度，那里说的是目录名大小写是否折叠。见 [Why §4.7](Why.md#47-低精度文件系统用-racy-保护)。

### 2.5.1 登记：一个文件如何变成一条曲目

从曲库往播放列表/队列加歌时，要保证曲目在 `tracks` 里有行，这个动作叫**登记**（`register_file`）。

```text
register_file(绝对路径):
1. 按 file_path 查 track_files
     命中 → 直接返回 track_id，不读标签、不碰文件
2. 没命中 → 走扫描器同一条单文件入库流程 → 返回 track_id
```

只在加入播放列表/队列时登记，不是任何文件进入应用都登记。见 [Why §3.29](Why.md#329-登记时先查路径)。

### 2.6 曲目-艺术家（多对多）

```sql
CREATE TABLE track_artists (
    track_id  INTEGER NOT NULL REFERENCES tracks(id)  ON DELETE CASCADE,
    artist_id INTEGER NOT NULL REFERENCES artists(id) ON DELETE CASCADE,
    role      TEXT    NOT NULL DEFAULT 'main',  -- 'main'|'featured'|'remixer'|'composer'
    position  INTEGER NOT NULL DEFAULT 0,       -- 显示顺序
    PRIMARY KEY (track_id, artist_id, role)
);
```

没有同步字段：它属于 `tracks` 的一部分，随曲目整体替换。

### 2.7 播放列表

```sql
CREATE TABLE playlists (
    id          INTEGER PRIMARY KEY,
    uid         TEXT    NOT NULL UNIQUE,
    name        TEXT    NOT NULL,
    description TEXT,
    kind        TEXT    NOT NULL DEFAULT 'manual',  -- 'manual' | 'smart'
    smart_query TEXT,                               -- kind='smart' 时的查询定义
    created_at  INTEGER NOT NULL,
    updated_at  INTEGER NOT NULL,
    updated_by  TEXT    NOT NULL,
    deleted_at  INTEGER
);

CREATE TABLE playlist_items (
    id          INTEGER PRIMARY KEY,

    -- 条目自身的 UUID。逐条同步的去重键，也是"这一条"的身份
    uid         TEXT    NOT NULL UNIQUE,

    playlist_id INTEGER NOT NULL REFERENCES playlists(id) ON DELETE CASCADE,

    -- 排序键：稀疏整数，间隔 1024。不用连续 position，见 §1 规则一
    order_key   INTEGER NOT NULL,

    -- 登记：这一条的标签从曲库的哪一项取。本机显示一律走它（见 §2.7.1）。
    -- 本机没有这条曲目时为 NULL，此时才退回下面的 ref_* 兜底显示。
    track_id    INTEGER REFERENCES tracks(id) ON DELETE SET NULL,

    -- 同步兜底：条目要跨设备，而对端的 track_id 与本机无关，靠这组值在对端
    -- 重新找到曲目并重新登记。本机显示**不读**它们（见 §2.7.1）。
    ref_fingerprint TEXT,            -- 内容指纹，跨设备重新登记的首选线索
    ref_title       TEXT,            -- 指纹没命中时的模糊匹配线索，兼显示兜底
    ref_artist      TEXT,
    ref_album       TEXT,
    ref_duration_ms INTEGER,

    added_at    INTEGER NOT NULL,

    -- 同步字段：条目现在是逐条同步的实体
    updated_at  INTEGER NOT NULL,
    updated_by  TEXT    NOT NULL,
    deleted_at  INTEGER              -- 条目墓碑，见 §7
);

CREATE INDEX idx_items_playlist ON playlist_items(playlist_id, order_key)
    WHERE deleted_at IS NULL;
CREATE INDEX idx_items_sync     ON playlist_items(updated_at);

-- 设备私有侧表：不参与同步，不进合并，不参与墓碑
CREATE TABLE playlist_item_sources (
    item_uid TEXT PRIMARY KEY REFERENCES playlist_items(uid) ON DELETE CASCADE,
    path     TEXT NOT NULL
);
```

**文件路径必须放在设备私有侧表 `playlist_item_sources` 里，不能放进 `playlist_items`。** 见 [Why §3.30](Why.md#330-文件路径在设备私有侧表)。

**不能建 `UNIQUE(playlist_id, ref_fingerprint)` 约束。** 见 [Why §3.31](Why.md#331-不能建-uniqueplaylist_id-ref_fingerprint)。

**`ref_uid` 没有了。** 曲库移出同步之后它失去了意义——两端根本没有共同的曲目 uid。跨设备唯一有效的引用键是 `ref_fingerprint`。

**条目要存 `ref_*`**，见 [Why §3.32](Why.md#332-条目要存-ref_)。

**不能把条目塞进 `playlists` 的一个 JSON 列。** 见 [Why §3.33](Why.md#333-条目不能塞进-json-列)。

### 2.7.1 标签只有一个来源：曲库

条目和队列**都不存标签**，只登记 `track_id`，显示时读 `tracks`。见 [Why §3.2](Why.md#32-标签只在曲库存一份)。

**加歌入口只有曲库一个。** 播放列表和队列都不能凭空加入文件，也不能直接互相拷贝，必须走「回曲库取到曲目 → 在目标里新建条目并登记 `track_id`」这一条路。列表 → 列表用复制不用引用；找不到就失败，不猜。见 [Why §3.34](Why.md#334-加歌入口只有曲库)。

**`ref_*` 是同步兜底，不是第二份真源**，只在"本机还没有登记"的窗口里生效：

| 用途 | 说明 |
| --- | --- |
| 对端重新登记的线索 | 首选 `ref_fingerprint`；未命中再用 `(ref_title, ref_artist, ref_album, ref_duration_ms)` 模糊匹配，时长容差 ±2 秒 |
| 显示兜底 | `track_id` 为空时用它显示歌名，不留空白行 |
| 缺失标记 | 兜底显示的行标为「缺失」灰显，文件到位后自动复活 |

它是登记那一刻的快照，之后不再维护。重新登记的时机是「条目从对端同步进来之后、首次显示之前」：命中就写入本机 `track_id`，不命中就留 NULL。

**删除曲目时 `track_id` 置 NULL**（`ON DELETE SET NULL`），条目退回 `ref_*` 显示并标缺失；不用 `CASCADE`。已有数据的迁移不做：旧条目按兜底规则显示，能看不能拷。

### 2.8 设置

```sql
CREATE TABLE settings (
    key        TEXT PRIMARY KEY,
    value      TEXT NOT NULL,            -- JSON 编码的值
    scope      TEXT NOT NULL DEFAULT 'shared',  -- 'shared' | 'device'

    updated_at INTEGER NOT NULL,
    updated_by TEXT    NOT NULL,
    deleted_at INTEGER
);
```

`scope` 是必要的：**有些设置天生不该同步。**

- `shared`：主题、语言、EQ 曲线、音量、播放模式、交叉淡化时长。
- `device`：输出设备名、缓冲帧数、**输出模式三档（`audio.output_mode`）**、**动态取色开关（`ui.dynamic_color`）**、窗口位置尺寸、**音乐库目录的勾选状态（见 §2.8.1.1，实际存在独立表里，不是设置键）**。Android 上「扫描方式」（`library.scan_method`，取值 `direct` / `saf`）作为设置项**预留但暂无第二个实现**——目录遍历是唯一实现，两种方式现在都会在枚举阶段落到同一份 `LibraryScanner::ingest()`（见 §2.8.2），差别只在"谁去调 `stat()`"。

见 [Why §3.35](Why.md#335-设置分-shared-与-device)。

`audio.output_mode` 取值 `Shared` / `Exclusive` / `BitPerfect`，默认 `Shared`。三档的语义与契约（尤其 `BitPerfect` 协商失败必须报错、不许静默降级）见 [Todolist.md](Todolist.md) 的 T-B15。

`ui.dynamic_color`（bool，默认 `false`）视觉规格的三条定案见 [Todolist.md](Todolist.md) 的 T-H16。

| 键 | 类型 | 默认 | 作用域 | 文案 |
| --- | --- | --- | --- | --- |
| `library.scan_on_start` | bool | `false` | `device` | 标题「启动时扫描变更」，副标题「在后台检查音乐库有没有新增或移动的文件」 |
| `library.scan_delay_seconds` | 整数 | `30` | `device` | 启动后延迟多久开始扫描。不暴露在 UI 上，留给调试 |

**音乐文件夹不放在 `settings` 里。** 见 [Why §3.36](Why.md#336-音乐文件夹不放在-settings-里)。

### 2.8.1.1 音乐文件夹：一张表 + 树上的勾选

```sql
CREATE TABLE IF NOT EXISTS library_folders (
    path     TEXT PRIMARY KEY,           -- 归一化后的绝对路径
    checked  INTEGER NOT NULL,           -- 1 = 显式勾选，0 = 显式取消
    added_at INTEGER NOT NULL
);
```

**只存显式设置过的节点。** 用户添加 `D:/Music`（默认勾选）后只在表里留一行；把 `D:/Music/Rock` 取消勾选后再加一行。中间层不存，生效状态按最长前缀匹配算出来。

**生效状态的解析：最长前缀匹配。**

```text
对目录 D，从 D 开始向上找，取第一个在 library_folders 里有行的祖先（含 D 自己）：
  找到且 checked = 1  → D 生效，扫描
  找到且 checked = 0  → D 不生效，跳过
  一直找到根都没有    → D 不生效（没有任何祖先被勾选）
```

**勾选/取消一个节点时清空它子树内的显式设置**：勾选 `D:/Music` 时删掉表里所有以 `D:/Music/` 开头的行，再写入 `D:/Music` 一行 `checked = 1`。

**半选框**：节点生效为勾选但子树里有显式取消的行（或反之）→ 显示半选。两端都有现成三态组件（Qt `CheckBox { tristate: true }`、Compose `TriStateCheckbox`）。

规则见 [Why §3.20](Why.md#320-音乐文件夹用最长前缀匹配)、[Why §3.36](Why.md#336-音乐文件夹不放在-settings-里)、[Why §3.37](Why.md#337-路径比较只折叠-ascii-大小写)。

**路径归一化（两端同一套规则）。** `normalize_folder_path()` 保留原始大小写，只统一分隔符（`\` → `/`）、折叠重复分隔符、去掉尾部分隔符（根 `/` 与 `D:` 除外）；比较一律走 `folder_path_key()` = 前者 + 全部 ASCII 字母转小写。两份实现都没有平台条件编译。

**不一致的后果是"两个键并成一个键"，不是"一个键裂成两个"。** NTFS / FUSE emulated / exFAT / FAT32 都折叠大小写，与 `folder_path_key()` 一致；ext4 默认与 F2FS 默认不折叠，于是 `Drums` 与 `drums` 两个真目录共用一个键 → 主键冲突 → 勾选 `Drums` 会覆盖勾选 `drums`。mtime 粒度是另一件事（§2.5 已按最坏情况 2 秒算），不受文件系统类型影响。

**Android 侧记录的路径必须是 `/storage/emulated/0/...` 形式**，见 [Why §3.37](Why.md#337-路径比较只折叠-ascii-大小写)。

SAF 仍用于"用户临时挑一个文件播放"，那条路径是 `content://` URI（进 `library_folders` 的只有真实绝对路径）。

### 2.8.2 曲库扫描的算法（它同时决定了两张表怎么用）

```text
手动触发（或 library.scan_on_start 打开时在启动后延迟触发）
  ↓
1. 从 library_folders 里取出所有 checked = 1 的行作为根，
   对每个根递归枚举，遇到 checked = 0 的显式取消节点就跳过整棵子树
   —— 只读元数据，不打开文件内容
  ↓
2. 一次性把所有 track_files.present 置 0
  ↓
3. 对每个枚举到的文件：
     a. 路径已在库中？ → 更新 size/mtime，present = 1
     b. 有 present = 0 且 (size, mtime) 相同的行？ → 认作重命名，改路径，不新增
     c. 按剥标签指纹查 tracks：
          找到 → 挂到该曲目（这是同一首歌的另一份拷贝）
          没找到 → 新建 tracks 行，再插入 track_files 行
  ↓
4. 刷新 tracks.has_local_file = EXISTS(present = 1 的文件行)
  ↓
5. 对还没算过指纹/标签的新文件，在后台逐步补齐（可随时中断）
```

**步骤 1 和步骤 3 必须分开，这个分界也是 API 的分界。** 步骤 1 只有 `stat`，3 秒就跑完，能给准确的"发现 N 个文件"进度；步骤 3 要读文件内容，慢得多。`LibraryScanner` 因此是三段：

| 接口 | 做的事 | 谁调 |
| --- | --- | --- |
| `scan(cancel, progress, out)` | 步骤 1–4 全跑 | Windows 与 Android 的默认路径 |
| `enumerate(cancel, progress, out_files, result)` | 只有步骤 1，`out_files` 是 `std::vector<ScannedFile>` | 想自己掌握枚举时 |
| `ingest(files, cancel, progress, out)` | 步骤 2–4，吃一份 `ScannedFile` 列表 | 枚举已在别处完成时 |

`ScannedFile` 只有五个字段：`path`、`folder`、`name`、`size`、`mtime_ms`。`scan()` 就是 `enumerate()` + `ingest()` 的串联，`core/tests/library_scanner_test.cpp` 的 `test_scan_equals_enumerate_then_ingest` 钉住两条路径结果一致且第二次 `scan()` 零变化。

拆分点、取消语义、`present` 置 0 的做法、不做文件系统监听的定案，见 [Why §4.4](Why.md#44-enumerate-与-ingest-拆开)。

**步骤 3c 的指纹计算是真正的瓶颈**，必须只在"新文件"或"内容变了"时才发生。

**取消勾选一个目录 = 它下面的文件不在场**：`present` 保持 0，`has_local_file` 变 0，界面灰条，`tracks` 行不删；重新勾选再扫即恢复，指纹走缓存。

**扫描进度可中断**：扫描在工作线程跑，播放不等待它；中途终止时已写入的行保留，下次从"还没算指纹的那些"继续。

### 2.9 播放队列（设备本地，不参与同步）

```sql
CREATE TABLE play_queue (
    id       INTEGER PRIMARY KEY,

    -- 条目自身的 UUID。队列每次整体重写，rowid 会变，侧表无从 join，所以条目
    -- 需要一个稳定的身份。这一列 DataModel 早期版本没有，是实现时补的。
    uid      TEXT    NOT NULL UNIQUE,

    position INTEGER NOT NULL,

    -- 登记：这条队列条目代表曲库里的哪一首。
    --
    -- 可空，与 playlist_items.track_id 同为 ON DELETE SET NULL：
    -- 曲库没有这一首（文件被删、被移走、或旧队列还没登记）时，条目要留着并显示
    -- 成"缺失"，不能静默消失。队列文件丢失不删除条目——用户要能看见
    -- 自己排过什么，再决定怎么办。
    track_id INTEGER REFERENCES tracks(id) ON DELETE SET NULL,

    -- 这条是怎么进队列的：决定 UI 上的颜色，也是你之前提的"插播要区分开"
    origin   TEXT    NOT NULL,
    -- 'user'     用户主动排进来的
    -- 'play_next' 临时插播，播完即弃
    -- 'context'  由专辑/播放列表自动续上的
    -- 'shuffle'  随机顺序生成的

    added_at INTEGER NOT NULL
);

-- 设备私有侧表：队列的条目是自己的实体（每次整体重写），rowid 不稳定，
-- 侧表按队列条目的 uid 关联，不按 play_queue.id
CREATE TABLE play_queue_sources (
    entry_uid TEXT PRIMARY KEY REFERENCES play_queue(uid) ON DELETE CASCADE,
    path      TEXT NOT NULL          -- 绝对路径，本机唯一
);

-- 队列的少量标量状态。目前只有一项：当前播放到哪一条（按条目 uid 记）。
-- 不用 play_queue.position 记：拖动排序会改 position，"当前播的是谁"不随之变化。
CREATE TABLE play_queue_meta (
    key   TEXT PRIMARY KEY,
    value TEXT NOT NULL
);
```

**`track_id` 可空，`ON DELETE SET NULL`。** 见 [Why §3.38](Why.md#338-队列条目的-track_id-可空)。`track_id` 为 NULL 表示"曲库没有这一首"，此时条目没有标签可读，界面显示文件名。

**登记时机**：`PlayQueueStore::load()` 读到 `track_id` 为空的旧条目时，按 `play_queue_sources.path` 调一次 `LibraryStore::register_file()` 重新登记，填回 `track_id` 并从 `tracks` 读标签。登记失败的那条保持 NULL。保存时写的是已经登记好的 `track_id`。

队列**不进同步**：两台设备的播放进度天然不同步，强行同步只会打架。它保存在本地，重启后恢复，仅此而已。

**队列和列表一样不存标签。** 标签一律读 `tracks`（§2.7.1），侧表只有路径。

`origin` 正是支撑「插播歌曲用颜色区分」的字段——UI 不需要猜测某条是插播的，它直接读这个值。

#### 四个 `origin` 分别是什么意思

| 值 | 谁写进去的 | 具体场景 | 播完之后 |
| --- | --- | --- | --- |
| `user` | 用户显式操作 | 「添加到队列」、整张专辑拖进队列、拖动排序后的行 | **留着**，除非用户清空 |
| `play_next` | 用户点「下一首播放」 | 正在听 A，想让 B 紧跟着播，但不打乱后面已排好的顺序 | **用完即弃** |
| `context` | 系统自动续 | 双击专辑/列表第 3 首开始播，系统按原序补齐后面 | 留着；当前播放上下文换掉时整批撤掉 |
| `shuffle` | 系统生成 | 同一上下文开了随机，顺序由洗牌算法生成 | 留着；播完一轮触发重洗 |

`user` 与 `context` 的区别在于谁决定的顺序；`play_next` 插在当前播放行紧后面，不追加到末尾；`shuffle` 记的是"这一行的顺序来自洗牌结果"，关闭随机后那些行变回 `context`（或 `user`）。洗牌顺序直接存在队列行的 `position` 里，不需要额外的表。见 [Why §3.39](Why.md#339-origin-四值)。

### 2.10 播放历史（参与同步）

同步见 [Why §3.40](Why.md#340-播放记录参与同步)。避免重复计数的办法是每条记录带自己的 `uid`：两台设备各播一次是两条记录，同一条记录同步两遍按 `uid` 去重。

```sql
CREATE TABLE play_history (
    id         INTEGER PRIMARY KEY,
    uid        TEXT    NOT NULL UNIQUE,   -- 记录自身的 UUID，同步去重键

    -- 曲目标识：用指纹，不用 uid。曲库不同步（§0.1），两端没有共同的曲目 uid，
    -- 只有指纹是两端独立算出来的同一个值。
    track_fingerprint TEXT NOT NULL,

    -- 统计聚合键，写入时按当时的标签算好并冻结。NULL = 这个文件没有标题标签，
    -- 统计时退回用 track_fingerprint 归入「未识别」（见 §2.15）
    work_key   TEXT,

    played_at  INTEGER NOT NULL,          -- 开始播放时间，Unix ms
    played_ms  INTEGER NOT NULL,          -- 实际播放时长（不是曲目时长）

    -- 结束方式
    end_reason TEXT    NOT NULL,
    -- 'completed'   播到结尾
    -- 'skipped'     用户主动跳过
    -- 'stopped'     用户停止/关闭
    -- 'error'       播放出错

    -- 记录发生时的曲目信息快照。即使曲目后来从库里删除，统计仍然成立。
    title_snapshot  TEXT,
    artist_snapshot TEXT,
    duration_ms     INTEGER,

    device_id  TEXT    NOT NULL,
    source     TEXT,                      -- 'album' | 'playlist' | 'search' | 'queue' | ...

    -- 写入时按当时的阈值算好并冻结，事后不再重算（见下）
    counted           INTEGER NOT NULL,   -- 0/1，这条算不算"听了一次"
    count_threshold   INTEGER NOT NULL,   -- 当时用的是百分之多少，仅供展示和排查

    updated_at INTEGER NOT NULL,          -- 与 §1 规则一致
    updated_by TEXT    NOT NULL
    -- 没有 deleted_at：播放历史不支持跨设备删除（§2.15）
);

CREATE INDEX idx_history_time  ON play_history(played_at DESC);
CREATE INDEX idx_history_track ON play_history(track_fingerprint, played_at DESC);
CREATE INDEX idx_history_work  ON play_history(work_key, played_at DESC) WHERE work_key IS NOT NULL;
CREATE INDEX idx_history_sync  ON play_history(updated_at);
```

**没有 `deleted_at`：播放历史不支持跨设备删除。** 用户可以在本机删掉某条收听记录（物理 `DELETE`），对端那条不受影响，下次同步也不会把它删回来——合并规则对 `play_history` 是 `INSERT ... ON CONFLICT(uid) DO NOTHING`，删除不会被传播，已存在的行也不会被改写。

**用 `track_fingerprint` 而非曲目 uid**：曲库不同步，两端的 uid 毫无关系，指纹是函数。**`work_key` 让换版本后统计不断**，且必须在写入时冻结（与 `counted` 同一条规则）。**三个快照列**用于统计时 JOIN 不到真实曲目兜底。见 [Why §3.16](Why.md#316-播放历史存快照)。

两种统计口径都从这两列算：`播放次数 = count(*) WHERE counted = 1`，`总听歌时长 = sum(played_ms)`（含跳过）。

### 「算不算一次播放」在写入时定死，之后不改

```text
写入时：counted = (played_ms * 100 >= duration_ms * 当时的阈值) ? 1 : 0
```

不做"改设置就重算全部历史"，见 [Why §3.41](Why.md#341-counted-不由-end_reason-决定)。代价是阈值只对新听的歌生效，统计口径不随设置漂移。

**设置项：**

| 键 | 类型 | 默认 | 作用域 | 文案 |
| --- | --- | --- | --- | --- |
| `library.play_count_threshold` | 整数（百分比） | `50` | `shared` | 标题「听够多少算一次播放」，副标题「更改阈值不会改变以前的计数」 |

副标题这句是必须的：改了阈值后旧数字不会变小，不提前讲清楚会被当成"设置没生效"。统计页面不加任何解释文字。

`count_threshold` 记下当时用的阈值，只用于排查。**判断依据不能是 `end_reason = 'completed'`**——听到 90% 跳过记的是 `skipped`，但按比例它应该算一次。

数据量见 [Why §3.42](Why.md#342-数据量与增量)。重复计数防护是同步时按 `uid` 做 `INSERT ... ON CONFLICT(uid) DO NOTHING`。

### 2.11 搜索：先用 LIKE，不用 FTS5

不用 FTS5 配 `trigram` 分词器：短于 3 字符的查询匹配不到任何东西，而中文歌名两字极多。`LIKE '%…%'` 在 20000 行曲库上是毫秒级。见 [Why §3.7](Why.md#37-检索用-like-不用-fts5)。

```sql
-- 一张普通的表，一个普通的索引（仅用于前缀匹配和排序，不用于子串搜索）
CREATE TABLE tracks_search (
    track_id   INTEGER PRIMARY KEY REFERENCES tracks(id) ON DELETE CASCADE,
    title_norm TEXT NOT NULL,
    artist_norm TEXT NOT NULL,
    album_norm TEXT NOT NULL
);
```

搜索走 `WHERE title_norm LIKE '%'||?||'%' OR artist_norm LIKE '%'||?||'%'`，输入时防抖约 150 ms，结果集上限 200 条。三列都用 §3 的归一化规则，所以大小写、变音符号、多余空格不影响命中。

再引入 FTS5 的时机是曲库超过 10 万首、或单次查询超过 30 ms；届时用 `unicode61` + 中文二元组分词，不用 trigram。

### 2.12 同步状态与同步日志

```sql
CREATE TABLE sync_state (
    remote       TEXT PRIMARY KEY,   -- WebDAV 路径或对端 device_id
    last_cursor  INTEGER NOT NULL DEFAULT 0,  -- 上次同步到的 updated_at 水位
    last_sync_at INTEGER,            -- 上次成功同步的时间
    last_error   TEXT
);
```

光有"上次成功时间"和"最后一条错误"不够。设置页要展示的是一份**上一次同步的分项报告**（哪几类成功、哪几类失败、失败项），而单个 `last_error` 字段只能记住最后一条，且会被下一次成功覆盖。故另存两份：

```sql
CREATE TABLE sync_runs (
    id          INTEGER PRIMARY KEY,
    started_at  INTEGER NOT NULL,
    finished_at INTEGER,
    trigger     TEXT    NOT NULL,
    result      TEXT    NOT NULL,

    CONSTRAINT ck_runs_trigger CHECK (trigger IN ('manual', 'auto')),
    CONSTRAINT ck_runs_result  CHECK (result  IN ('ok', 'no_change', 'partial', 'failed'))
);

CREATE INDEX idx_sync_runs_started ON sync_runs(started_at);

CREATE TABLE sync_run_items (
    run_id    INTEGER NOT NULL REFERENCES sync_runs(id) ON DELETE CASCADE,
    category  TEXT NOT NULL,
    result    TEXT NOT NULL,
    -- 对端推给本机的条数 / 本机推给对端的条数，用于"同步了几项"的展示
    count_in  INTEGER NOT NULL DEFAULT 0,
    count_out INTEGER NOT NULL DEFAULT 0,
    detail    TEXT,

    PRIMARY KEY (run_id, category),
    CONSTRAINT ck_items_result CHECK (result IN ('ok', 'no_change', 'failed', 'skipped'))
);
```

`category` 是同步的分类，不是表名，给用户看的是可读名字：`settings` / `playlists` / `ratings` / `history` / `devices`。用户不关心 `playlist_items` 和 `playlists` 是两张表，只关心"播放列表同步了吗"。

`sync_runs` 与 `sync_run_items` **都不参与同步**，是纯本机日志，见 [Why §3.43](Why.md#343-同步日志分两张表)。

### 2.13 歌词

**不建表。** 歌词从文件读，读完即用，不进数据库。见 [Why §3.44](Why.md#344-歌词不建表)。

**解析顺序（这是唯一需要写死的规则）：**

```text
1. 内嵌歌词        总是优先，无论开关如何
        ↓ 没有
2. 同目录同名 .lrc  仅当设置开关打开
        ↓ 没有
3. 显示"暂无歌词"
```

**设置项：**

| 键 | 类型 | 默认 | 作用域 | 文案 |
| --- | --- | --- | --- | --- |
| `lyrics.external_lrc` | bool | `false` | `shared` | 标题「从 .lrc 中获取歌词」，副标题「总是优先获取内嵌歌词」 |

副标题是行为说明：打开它不会让 .lrc 覆盖内嵌歌词，只是在内嵌缺失时多一条回退路径。

**默认关闭**：内嵌歌词通常更准确、时间轴也对得上。

**编码按五级顺序探测**：BOM → UTF-8 严格校验 → GB18030 → Shift-JIS → Latin-1 兜底。

**不参与同步**：歌词跟着文件走，不是用户数据。

### 2.14 星级评分（参与同步）

曲库不同步，所以评分不能挂在 `tracks` 上——那张表两端根本不对齐。评分必须以**指纹**为键独立成表：

```sql
CREATE TABLE track_ratings (
    id          INTEGER PRIMARY KEY,
    fingerprint TEXT    NOT NULL UNIQUE,   -- 键就是内容指纹，两端独立算得一致
    rating      INTEGER NOT NULL,          -- 0-5 星；0 = 用户明确清除到未评分

    updated_at  INTEGER NOT NULL,
    updated_by  TEXT    NOT NULL
);

CREATE INDEX idx_ratings_sync ON track_ratings(updated_at);
```

**没有 `deleted_at`。** 清除评分用 `rating = 0` 表达，那也是一次带时间戳的写。见 [Why §3.45](Why.md#345-评分用-0-而不是-null-表示未评分)。

**换了版本评分就没了**：评分以指纹为键。将来若要跨版本保留，可以用 `work_key` 做一次性迁移，但不能把它直接当评分键。

### 2.15 统计（参与同步）

播放历史是**明细**，统计是**累计值**。两者分开存，用途不同：明细是凭证（"什么时候听的"），汇总是统计页要读的东西（"总共听了多少次"）。

```sql
CREATE TABLE play_stats (
    -- 一台设备一个作品只写一行。两台设备永远不会写同一行，所以同步时永远是新插入、
    -- 不需要任何冲突处理 —— 合并就是"行取并集"
    stats_key  TEXT    NOT NULL,      -- 已识别：work_key（§4.6）；未识别：曲目 fingerprint
    device_id  TEXT    NOT NULL,

    identified INTEGER NOT NULL DEFAULT 1,  -- 1 = 有作品身份；0 = 未识别（当时没有标题标签）

    play_count      INTEGER NOT NULL DEFAULT 0,  -- 按 counted=1 累加的次数
    total_played_ms INTEGER NOT NULL DEFAULT 0,  -- 累计收听时长，含跳过

    last_played_at  INTEGER,          -- 最近一次收听时间
    title_snapshot  TEXT,             -- 显示用，从最近一次记录里取
    artist_snapshot TEXT,

    updated_at INTEGER NOT NULL,
    updated_by TEXT    NOT NULL,

    CHECK (identified IN (0, 1)),
    PRIMARY KEY (stats_key, device_id)
);
```

**不能"一首歌一行存总计数 + last-write-wins"**：PC 听 5 次、手机听 3 次，LWW 后得到 3。双主键让每台设备只写自己那一行，合并 = 行取并集。见 [Why §3.12](Why.md#312-play_stats-用双主键)。

附带好处：清掉播放历史明细，汇总不缩水。

**没有标题标签的文件归到「未识别」，不丢弃**：`stats_key` 退回该曲目的 `fingerprint`，`identified = 0`。见 [Why §3.46](Why.md#346-未识别文件计入总量)。

| 用途 | 算不算未识别 |
| --- | --- |
| 总收听时长、总听歌次数 | **算**，它们是真实发生的时间 |
| 总曲数 | **算**，一首没名没姓的歌也是一首 |
| 「次数排行」列表 | **不算**，榜单上出现 `01`、`Track 01` 三次毫无意义 |

两类键存在同一个 `stats_key` 列里不会互相干扰：`work_key` 形如 `周杰伦\x1f晴天`，`fingerprint` 是 64 位十六进制串，两者的字符集不可能撞上。

**不在曲目识别出来之后再合并进作品键**：那等于让统计回溯修改，破坏"写入时冻结"（§2.10 的 `counted` 是同一条规则）。

**汇总表读取（三条）。** 注意读的是视图 `v_stats`，不是 `play_stats` 本身——被用户手动删掉的条目必须从统计里消失，隐藏标记在另一张表上（见下）：

| 条目 | SQL |
| --- | --- |
| 总收听时长 | `SELECT SUM(total_played_ms) FROM v_stats` |
| 总曲数 | `SELECT COUNT(*) FROM v_stats` |
| 次数排行 | `SELECT stats_key, play_count AS n FROM v_stats WHERE identified = 1 ORDER BY n DESC LIMIT ?` |

「次数排行」做成一项**列表**，0 次的不进列表。`total_played_ms` 仍要存，「总收听时长」需要它。前两条**不带** `identified = 1` 过滤，总量要包含未识别文件。

#### 手动删除「次数排行」条目

不是删掉本机那一行——本机只有自己那一行，物理删掉对端那行下次同步还会推回来。所以要一个**跨设备生效的隐藏标记**：

```sql
CREATE TABLE stats_hidden (
    -- 被用户手动从统计里移除的作品。带同步字段，是两个设备都能看见的实体
    stats_key   TEXT    PRIMARY KEY,     -- 与 play_stats.stats_key 同一套键
    hidden_at   INTEGER NOT NULL,        -- 用户点"删除"的时刻
    restored_at INTEGER,                 -- 之后又重新统计的时刻；NULL = 一直隐藏

    updated_at  INTEGER NOT NULL,
    updated_by  TEXT    NOT NULL
);
```

可见性判定写进读取视图，`play_stats` 本身的聚合 SQL 不变：

```sql
CREATE VIEW v_stats AS
SELECT s.stats_key,
       s.identified,
       SUM(s.play_count)      AS play_count,
       SUM(s.total_played_ms) AS total_played_ms
FROM play_stats s
LEFT JOIN stats_hidden h ON h.stats_key = s.stats_key
WHERE -- 没有隐藏记录：正常显示
      (h.stats_key IS NULL
       -- 或者用户后来听过了，恢复显示
       OR (h.restored_at IS NOT NULL AND h.restored_at > h.hidden_at))
      -- 恢复之后，只认 restored_at 之后产生的计数，旧的作废
  AND (h.stats_key IS NULL
       OR h.restored_at IS NULL
       OR s.updated_at >= h.restored_at)
GROUP BY s.stats_key, s.identified
HAVING SUM(s.play_count) > 0;
```

**两条约束，缺一条功能就是坏的**，见 [Why §3.13](Why.md#313-stats_hidden-必须有-restored_at)：

1. **隐藏行必须先于 `play_stats` 行合并**，否则统计页会先闪出旧数字再归零。合并顺序是协议的一部分。
2. **必须有 `restored_at` 边界**：只算 `updated_at >= restored_at` 的行，删除之后新听的才算数。

**清理策略**：`restored_at` 已过去的隐藏行与 `updated_at < restored_at` 的 `play_stats` 旧行可以删掉，这是确定性动作，两端各自清理后结果一致。`last_played_at` 与快照列跟着 `play_stats` 行走，不需要额外处理。

**删除的是「作品」，不是「这次收听」**，见 [Why §3.47](Why.md#347-汇总条目删除是跨设备的)。播放历史明细里删某一次收听是另一件事：只在本机删除，对端不受影响（§2.10）。

**入口是长按 / 右键 + 二次确认。** 排行榜每行不常驻删除按钮，避免误触；确认框写明"会把这件作品从所有设备的排行里移除，播放历史不受影响"。

### 2.15.1 播放历史的两种视图：列表 + 日历

播放历史页有两个视图，切换在页面顶部：

**列表**：按 `played_at` 倒序分页，每行显示歌名、艺术家、播放时长、结束方式、来源设备。直接走 `idx_history_time ON play_history(played_at DESC)`。

**日历**：像日历一样按月铺格子，每格一个日期，格子里显示当天的播放次数（可切换显示总时长）。点某天展开当天的记录列表。

```sql
-- 日历：按本地日期聚合。local_day() 是注册进 SQLite 的自定义函数，见下
SELECT local_day(played_at) AS d,
       COUNT(*)             AS plays,
       SUM(played_ms)       AS ms
FROM play_history
WHERE played_at >= ? AND played_at < ?      -- 先按毫秒范围裁剪，命中 idx_history_time
GROUP BY d
ORDER BY d;
```

**时区分桶必须用自定义函数**，不能用 `played_at + 固定偏移`。这段 SQL 依赖应用注册的 `local_day()`，直接丢进 `sqlite3` 命令行会报 `no such function`。见 [Why §3.48](Why.md#348-时区分桶必须用自定义函数)。

**日历不预先分桶存表**，直接查明细。**时间维度依赖历史保留策略**，这是有意的。**碰撞不处理**（`Intro`、`无题` 这类会撞，影响可接受）。

### 2.16 编辑曲目标签

设置里提供一个「编辑标签」入口：读出文件内的标签显示，改完写回文件，然后重新读取该曲目信息。

**改的是文件，不是数据库。** 库是本机缓存，文件才是真源，所以写的顺序是**写文件 → 更新库**。

**不重算指纹。** 指纹对音频区间算（§4），写标签改的是标签区间。要跟着更新的只是 `tracks.file_size` / `file_mtime` 与 `track_files.fp_size` / `fp_mtime` / `fp_verified_at`。见 [Why §3.19](Why.md#319-改标签不重算指纹)。

**一次编辑只改一个文件**：标签落实在文件本身，同一首歌的另一份拷贝保持原样。

**唯一会变的是 `work_key`。** 它是「艺术家 + 标题」的归一化结果（§4.6），改了标题它必然变——比如 `周杰伦\x1f晴天` 改成 `周杰伦\x1f晴天修正版`。而 `play_stats` 里那 42 次挂在**旧键**上（写入时冻结，见 §2.15）。

**这个残留在当前设计里不处理。** 已确认的取舍：改完标题之后，统计页用新标题搜不到历史，旧的那 42 次还在，只是挂在一个搜索不到的名字下；新产生的收听进新键。

写回标签的两个实现约束：一是写之前重新读一次原文件标签（不能拿库里可能过期的缓存去覆盖），二是写失败（文件只读、被占用、磁盘满）必须报错并保留原文件不动——宁可不改，也不能写坏文件。

---

## 3. 名称归一化（`name_norm` / `title_norm` / `pinyin_key`）

### 3.1 匹配键

入库时对艺术家名和专辑名做统一处理，生成匹配键：

1. Unicode NFC 规范化（Windows 与 Android 都是 NFC，但导入的文件可能带 NFD）
2. 小写化
3. 去掉变音符号（`Beyoncé` → `beyonce`）
4. 折叠连续空白为单个空格，去首尾空白
5. 去掉开头的 `the ` 前缀（`The Beatles` → `beatles`）

**这是给"判断是不是同一个人"用的，不是给显示用的**：显示名在 `name` 列里原样保留，归一化只是并排的第二列。不归一化的后果与各步的边际收益见 [Why §3.50](Why.md#350-名称归一化只做五步)。

**有意不合并的**（需要别名表或繁简转换表，另开设计）：`Simon & Garfunkel` vs `Simon and Garfunkel`、`AC/DC` vs `ACDC`、简体 `周杰伦` vs 繁体 `周杰倫`、`五月天` vs `MAYDAY`。

### 3.2 排序键：`pinyin_key`（替代已删除的 `sort_name`）

**已删除 `artists.sort_name`。** 它原本存 "Beatles, The" 这类排序串，但它排得比 `name_norm` 差：带变音符号时 `ö` = U+00F6 会被 SQLite 按码位排到 `z` 之后，`Björk` 掉到 B 区末尾；`name_norm` 去变音符号后落在 `o` 的位置。英文排序直接用 `ORDER BY name_norm`。见 [Why §3.51](Why.md#351-排序键删掉-sort_name)。

**但 `ORDER BY name_norm` 对中文是码位序，不是拼音序。**

```text
库里的顺序（码位序）：五月天 周杰伦 张学友 李荣浩 林俊杰 王菲 薛之谦 邓紫棋 陈奕迅
用户期望（拼音序）   ：陈奕迅 邓紫棋 林俊杰 李荣浩 王菲 五月天 薛之谦 张学友 周杰伦
```

**方案：自带一张小型汉字→拼音表，扫描时算出 `pinyin_key` 列，排序走这列。**

```text
artists.pinyin_key = "zhou\x00jie\x00lun"     -- 逐字拼音，\x00 分隔
ORDER BY pinyin_key                            -- 走覆盖索引
```

用存储列、不注册自定义 collation，见 [Why §3.8](Why.md#38-pinyin_key-是存储列)：覆盖索引是微秒级、自定义 collation 是全量排序；索引在未注册该 collation 的连接上会直接报错，跨设备一致性也没保证。

| 项 | 数值 |
| --- | --- |
| 字典体积 | 20902 个汉字（U+4E00–U+9FA5 全区间）、411 个音节，紧凑表约 44 KiB |
| 存储 | 只放 `artists` / `albums`，不放 `tracks` |
| 生成耗时 | 2 万个名字 7.3 ms（Python）；C++ 快 20–50 倍，可忽略 |

**必须逐字比较，不能把整个名字的拼音拼成一串再比**：`李荣浩`(`lironghao`) vs `林俊杰`(`linjunjie`) 整串拼接得出 `lin < lir`（错），逐字比较 `li` 是 `lin` 的前缀（对）。用 `\x00` 分隔拼接等价于逐字比较。

**多音字按第一读音固定**，不根据上下文猜。超出字典的汉字按原字符码位兜底。

**v0.3 扫描时填充**：列现在就加进表结构（可 NULL），但之前不填值、不排序，避免将来 ALTER TABLE 触发重建。


---

## 4. 跨设备曲目身份：`fingerprint`

同一个"曲目内容指纹"在四张表里出现，列名不同是上下文需要，不是笔误（见 [Why §3.52](Why.md#352-指纹在四张表里列名不同)）：

| 表 | 列名 | 命名依据 |
| --- | --- | --- |
| `tracks` | `fingerprint` | 曲库自己的身份列 |
| `track_ratings` | `fingerprint` | 评分直接以曲目身份为键，不需要前缀 |
| `play_history` | `track_fingerprint` | 同表还有 `work_key`，必须区分"哪首歌"与"统计键" |
| `playlist_items` | `ref_fingerprint` | `ref_*` 是一组同步兜底值，前缀表示"不是真源" |

**问题：** Windows 上「晴天」的 `track_id` 是 42，Android 上是 917。播放列表引用哪个？路径两端不可能一样；标签在专辑版和精选集版里可能不同，还会撞名。

**方案：内容指纹，但先剥标签。**

```text
fingerprint = SHA-256( audio_len_bytes
                     ‖ first 256 KiB of audio payload
                     ‖ last  256 KiB of audio payload )

其中 audio payload = 已定位的音频区间，标签区不算
     （ID3v2 / APEv2 / ID3v1 / Lyrics3 / FLAC metadata block / MP4 box 头 / OGG 头 packet）
```

**"头尾各 256 KiB"是对音频区间取的，不是对文件取的。** 见 [Why §3.10](Why.md#310-指纹对音频区间取头尾)：FLAC 的 `PICTURE` block 可以大到几百 KB。

**必须先剥标签。** 不剥的话写入 217 字节的 ID3v2 标签就改变头尾哈希，同一首歌变成两首歌，播放次数和评分随之丢失。剥标签后同一段音频在裸音频、ID3v2 体 200 / 3000 字节、尾部加 APEv2、再加 ID3v1 五种形态下指纹完全一致。

**各容器的音频区间怎么定位。** 只对四种主力格式做精确解析，其余按整文件头尾退化：

| 容器 | 标签位置 | 音频区间 | 定位代价 |
| --- | --- | --- | --- |
| MP3 / MP2 / AAC(ADTS) / APE / WavPack | ID3v2 在头、APEv2 与 ID3v1 在尾 | 去掉头尾标签后的整段 | 读 10 字节判魔数 |
| FLAC | `VORBIS_COMMENT` / `PICTURE` 等 metadata block 链在音频帧之前 | 最后一个 metadata block 之后到 EOF | 顺序遍历 block 链（每个 4 字节头：1 bit last + 7 bit type + 24 bit 长度） |
| MP4 / M4A | `moov.udta.meta.ilst`，`mdat` 可能在前也可能在后 | 顶层 box 里的 `mdat` 载荷（跳 8 或 16 字节 box 头） | 遍历顶层 box，`moov` 在前后都成立 |
| OGG / Opus | Vorbis comment 在第二个 page 的 packet 里；Opus 在 `OpusTags` | 跳过头部 packet（Vorbis 3 个 / Opus 2 个）之后的音频 packet 区间 | 遍历 page 链 |
| 其余 17 种扩展名 | 不做解析 | 整文件头尾 | 零 |

**代价是"一次容器头解析"。** MP3 只是把起点从 0 挪到 `10 + syncsafe(tag_size)`、终点挪到标签之前；FLAC / MP4 / OGG 要遍历一遍容器头，常数级、与文件大小无关。仍然只读 512 KiB 音频。

**头部标签的剥法：** 读前 10 字节，`ID3` 魔数命中则标签长度 = 10 + syncsafe 长度（syncsafe：每字节只用低 7 位），若 flags 的第 4 位（`0x10`）置位则再加 10 字节 footer。

**尾部标签的剥法（循环最多 8 次，允许叠加）：** `TAG` 结尾 → 减 128 字节；`APETAGEX` 结尾 → 从 footer 的 size 字段减掉；两者可交替出现。

选这个方案见 [Why §3.53](Why.md#353-指纹与路径时间标签无关)：与路径无关、与时间无关、与标签无关、快、碰撞概率可忽略。

**用 SHA-256，不用 xxHash / CityHash。** 四条依据按重要性排：①只在第一次见到文件时算，之后靠 `(file_size, file_mtime, fp_verified_at)` 判据（§2.5）；②它是曲库主键，换算法 = 全库指纹作废；③碰撞后果不对称，两首不同的歌被合并是数据损坏而非显示错误；④自写 SHA-256 只有约 150 行、零依赖（见 [Dependencise](Dependencise.md)）。

> 如果将来扫十万首、首扫时间变成用户可感知的问题，正确的优化是**并行**或换用 CPU 的 `sha2` 指令（ARMv8 有），不换碰撞后无法解释的算法。

**局限（必须接受）：** ①同一首歌的 FLAC 版和 MP3 版指纹不同，会被当成两首歌（跨编码识别需要声学指纹，列入将来）；②文件中间音频数据的改动检测不到；③标签长度被改动但音频相同时指纹不变——这正是我们要的。

**解析链：** 对端拿着 `ref_fingerprint` 来找，命中就绑定 `track_id`；没命中退回用 `(ref_title, ref_artist, ref_album, ref_duration_ms)` 做模糊匹配（时长容差 ±2 秒）；都不中，标记为「缺失」保留条目。

### 4.6 `work_key`：统计聚合键

指纹解决"这个文件是哪首歌"，但统计要回答的是另一个问题：**换了个版本之后，还应该算同一首歌吗？**

```text
fingerprint  一首歌 = 一个文件身份。换版本 = 换指纹 = 新曲目。
             用途：文件去重、播放列表定位、评分、播放历史回指曲目

work_key     统计聚合键 = 归一化(艺术家) + 归一化(标题)
             换版本后 work_key 不变 → 统计接上
             用途：播放次数、总收听时长
```

两者的分工见 [Why §3.54](Why.md#354-work_key-与-fingerprint-的分工)。

**不用文件名做这个键**：文件名既会撞（`01` 被多个文件共享），也救不了换版本场景（加后缀、加音轨号、加艺术家前缀，basename 全变）。

**归一化规则：**

```text
work_key = norm(artist_name) + "\x1f" + norm(title)

artist_name = tracks.primary_artist_id 指向的 artists.name（主艺术家）
title       = tracks.title

norm(s):
  1. NFKC 规范化（全角转半角）
  2. casefold()（比 lower() 更彻底，能处理 ß→ss 这类）
  3. 去掉空白字符
  4. 去掉标点 [\s\-_·・.,，。、!！?？'"“”‘’()（）\[\]【】]
```

用 `\x1f`（单元分隔符，ASCII 不可打印）分隔，不用空格，避免两段拼接后撞在一起。

**艺术家必须取「主艺术家」，不能取原始标签串**：取原始串的话 `A feat. B` 与 `A ft. B` 归一化后得到 `afeatb` 和 `aftb`，判成两首。`primary_artist_id`（`track_artists` 里 `role='main'` 且 `position` 最小那一位）由标签解析得出，两端一致。见 [Why §3.49](Why.md#349-work_key-用主艺术家不带专辑)。

**能力边界：**

| 场景 | 合并？ |
| --- | --- |
| MP3 → FLAC（标签不变） | ✅ |
| 标题尾部多余空格 | ✅ |
| 全角括号 vs 半角括号 | ✅ |
| `Qing Tian` / `qing tian` | ✅ |
| 繁简（`周杰伦` vs `周杰倫`） | ❌ |
| `晴天` vs `晴天 (Live)` | ❌（有意分开） |
| `晴天` vs 别人的翻唱 | ❌ |

**不带专辑**：加上专辑会把「换了来源、专辑不同」这个最常见的换版本场景断开。**不剥括号**：`(Live)`、`(Remastered 2011)` 和标题挤在同一对括号里，剥括号会一起剥掉；现场版是另一段真实演出，分开统计更诚实。

**没有标题标签的文件归到「未识别」**，`stats_key` 退回用 `fingerprint`、`identified = 0`：用文件名兜底会把大量不同歌曲合并成一个键，但"听了 12 次"不该蒸发，所以计入总量、不进排行榜（见 §2.15）。

**碰撞不处理**：98.7% 的作品键只含 1 首，最大的键只有 3 个文件，处理它需要额外启发式规则，成本大于收益。

---

## 5. 时长存毫秒

`duration_ms` 是 `INTEGER` 毫秒，不是秒。

原则：**入库存源数据能给的精度，只在显示层取整一次**，不在每个用到它的地方各取整一次。

毫秒与秒的误差累积、存储成本对比见 [Why §3.17](Why.md#317-时长存毫秒)。

---

## 6. 智能播放列表：用 JSON 语法树，不用 SQL 也不写文本 DSL

**实现顺序：这一整节推后到 v0.5 之后的版本再做。** 设计保留：表结构里已经有 `playlists.kind` 和 `smart_query` 两列（现在删掉将来还要改表），且它是数据模型的测压点——`play_stats` 的跨设备聚合、`track_ratings` 的 JOIN、`work_key` 的统计口径、`is_missing` 的反向映射，都是为智能列表查得对而设计的。

否掉 SQL 片段（注入面、导入别人的播放列表等于远程代码执行、绑死 SQLite）与文本 DSL（要写词法/语法分析器、错误提示、引号转义，而这套语法最终只服务于下拉菜单）的取舍，见 [Why §3.18](Why.md#318-智能列表用-json-白名单)。

### 6.3 采用方案：JSON 语法树 + 白名单编译

`playlists.smart_query` 存一段 JSON：

```json
{
  "all": [
    { "field": "genre",       "op": "is",      "value": "Rock" },
    { "field": "duration_ms", "op": "greater", "value": 180000 },
    { "any": [
        { "field": "play_count",   "op": "less", "value": 3 },
        { "field": "last_played",  "op": "before_days", "value": 90 }
    ]}
  ]
}
```

三个逻辑节点：`{"all": [...]}`、`{"any": [...]}`、`{"not": {...}}`，可任意嵌套。一个叶子节点是 `{field, op, value}`。

**安全性来自编译方式，不来自输入校验。** 编译过程是这样的：

```text
1. field  → 查白名单表，得到固定的 SQL 列名。查不到 → 拒绝。
             （用户提供的字符串永远不会出现在 SQL 文本里）
2. op     → 查该字段类型允许的算子表，得到固定的 SQL 片段。
             （"is"/"contains"/"between"/"before_days"/"within_days" 各自映射到硬编码的片段）
3. value  → 永远作为绑定参数 ? 传入，从不拼接。
4. 嵌套深度超过 8 层 → 拒绝（防构造病态查询拖垮 UI）。
5. 叶子节点总数超过 64 → 拒绝。
```

结果是：**编译出来的 SQL 语句结构完全由白名单决定，用户数据只以 `?` 占位符进入**。恶意 JSON 的最坏结果是"查询条件不成立"，不可能是"执行了别的语句"。

### 6.4 字段白名单

| 字段 | 类型 | 允许的算子 | 说明 |
| --- | --- | --- | --- |
| `title` | 文本 | `is` `contains` `starts` | 走归一化列 |
| `artist` | 文本 | `is` `contains` | |
| `album` | 文本 | `is` `contains` | |
| `genre` | 文本 | `is` `contains` | |
| `year` | 整数 | `is` `greater` `less` `between` | |
| `duration_ms` | 整数 | `greater` `less` `between` | UI 上用分钟输入，存储用毫秒 |
| `bitrate` | 整数 | `greater` `less` `between` | |
| `sample_rate` | 整数 | `is` `greater` `less` | |
| `codec` | 文本 | `is` | `flac`/`mp3`/… |
| `channels` | 整数 | `is` | |
| `added_at` | 时间 | `within_days` `before_days` | 距今天数（UI 上填天数，不填毫秒戳） |
| `last_played` | 时间 | `within_days` `before_days` `never` | 关联 `play_history`；`never` = 从没听过 |
| `play_count` | 整数 | `is` `greater` `less` `between` | 关联 `play_history` |
| `total_played_ms` | 整数 | `greater` `less` `between` | 总收听时长 |
| `rating` | 整数 | `is` `greater` `less` | 星级评分，0–5，0 = 未评分；见 §2.14 |
| `is_missing` | 布尔 | `is` | `true` = 库里但本机无文件 |

**`last_played` / `play_count` / `total_played_ms` 是派生字段**，不在 `tracks` 表里，编译时 LEFT JOIN 到 `play_history` 的聚合子查询，默认就是两端合并后的数字（§2.10）。

**`within_days` 与 `before_days` 必须是两个算子，不能用 `NOT before_days` 代替 `within_days`**：`NULL` 的三值逻辑会让「从没听过」混进「最近听过」。编译形式固定为：

```text
before_days  → col IS NOT NULL AND col <  ?
within_days  → col IS NOT NULL AND col >= ?
```

`IS NOT NULL` 守卫两个方向都不能去掉：去掉后 `before_days` 会把「从没听过」算成「很久以前听过」。


**`rating` 编译成 LEFT JOIN `track_ratings`**（§2.14），连接键是 `fingerprint`，不是 `work_key`——评分是"对这个文件的评价"，换版本就是另一首歌。

### 6.5 存储与同步

`smart_query` 是一个 `TEXT` 列，里面是 JSON 文本。它属于 `playlists` 实体，随播放列表一起同步（§1 规则一：整实体替换）。

**同步的是查询定义，不是查询结果**：两端曲库不同，同步结果集毫无意义。

**版本兼容：** JSON 里带 `"version": 1`，旧客户端遇到不认识的字段就把整个智能播放列表标记为不可用，不静默忽略那一条条件——那会让列表内容和名字不符。

### 6.6 结果不设上限：全部显示，靠分页控制开销

**查询不加 `LIMIT`。** 真正要控制的不是结果条数，而是**一次读进内存的字段数**。Qt 的 `ListView` / `TableView` 只渲染可见区域但需要按索引取行，所以做法是**游标分页**：

```text
SELECT t.id, t.title, a.name, t.duration_ms, t.album_id
FROM ... WHERE <编译出的条件>
ORDER BY <排序键>, t.id ASC
LIMIT 100 OFFSET ?
```

列表只需要 id / 标题 / 艺术家 / 时长四五个字段；`year`、`bitrate`、`codec`、封面路径等按 id 单独查。这样即便 20 万首全命中，常驻内存也只有一个窗口的量。

**排序键必须有确定性兜底**：排序通常"按添加时间""按标题"，两者都可能重复，顺序不稳定会让同一首歌在两页里都出现或都没有，所以任何排序后都追加 `, t.id ASC`。

---

## 7. 同步协议草案

分两阶段，先做简单的。

### 阶段一：快照备份（v0.3）

用户点「导出」，得到一个文件（SQLite 数据库或 JSON），包含所有 `shared` 范围的表，含墓碑。用户点「导入」，按照规则同步。

这个阶段**不需要 `updated_at`**，纯快照，但表结构已经用对了，阶段二不用改表。

**导出内容就是 §0.1 右边那一列**，曲库不在里面，所以备份文件只有几百 KB。恢复到空白曲库上时，播放列表条目会全部变成「缺失」灰条保留，等文件拷过去扫描一次，凭 `ref_fingerprint` 自动复活。

### 阶段二：WebDAV 双向合并（v0.6）

```text
musicplayer3/
├── snapshots/
│   ├── {device_id}-{timestamp}.db     ← 每台设备上传自己的
│   └── ...
└── manifest.json                       ← 各设备最后同步时间
```

合并算法，对每一行：

```text
对 (表, 稳定键) 这个键：
   本地没有、远端有        → 插入远端行
   远端没有、本地有        → 保留（可能是对方还没同步过）
   两边都有：
      按 (updated_at, updated_by) 取大的，整行替换
      deleted_at 只是这一行里的一个普通列，不参与特殊判断
```

不同表的稳定键不同：

| 表 | 稳定键 |
| --- | --- |
| `playlists` | `uid` |
| `playlist_items` | `uid` |
| `settings` | `key` |
| `play_history` | `uid` |
| `track_ratings` | `fingerprint` |
| `play_stats` | `(stats_key, device_id)` |
| `stats_hidden` | `stats_key` |

**`play_stats` 是唯一不需要合并规则的表**：两台设备永远不会写同一行（主键里有 `device_id`），同步就是"把对端的行搬过来"。

**`stats_hidden` 要先于 `play_stats` 合并**（§2.15），否则统计页会先闪出旧的次数再归零。合并顺序写进协议。

**不要把 `deleted_at` 写成单独的判断分支**：任何"某列非空就永远保留"的规则都是单向棘轮，用户在对端重新加回的歌本机再也收不到。见 [Why §3.14](Why.md#314-墓碑必须是普通列)。

`updated_by` 参与比较：两台设备时钟可能差几秒，同一毫秒修改时用设备 ID 做确定性裁决，避免"每次同步结果都不一样"。

**已知局限：** last-write-wins 靠系统时钟，手机时钟被调快 5 分钟就在冲突里永远赢。见 [Why §3.61](Why.md#361-last-write-wins-的已知局限)。

### 增量水位的定义

`sync_state.last_cursor` **必须定义为「从对端见过的最大的 `updated_at`」，不是「本机上次同步的时钟时刻」**。慢钟设备（手机慢 1 天）离线写 3 条再与 PC 同步：按前者拉到 3 / 3，按后者拉到 0 / 3——水位来自对端写过的值，慢钟设备写入的下一行总比它自己的上一行大。这不需要额外状态，也不需要时钟同步。

**唯一的漏洞**是同一台设备的时钟往回跳，此后新写的行全部低于水位 → 漏行。补救不需要代码：设置页的「强制全量同步」把 `last_cursor` 置 0 重拉一遍，数据幂等。

### 增量传输：按 `updated_at` 水位

每次同步只传 `updated_at > 上次水位` 的行。曲库不同步之后，数据量比原先估算的小得多：

| 场景 | 大小 |
| --- | --- |
| 播放列表 + 设置（几百条），gzip | 几十 KiB |
| 每天新增播放历史（45 条） | 7.0 KiB 原始 / 约 1.8 KiB 压缩后 |
| 播放历史 1 年（16000 条），gzip | **1.12 MiB** |
| 播放历史 10 年 | 十 MB 量级 |

**播放历史是唯一会长大的那一项**，稳态每年约 1 MiB（gzip 后），日常增量不到 2 KiB，所以不需要归档策略。

⚠️ **增量拉取看不到删除**：被删掉的行不会再被推送。需要传播删除的表必须让删除表现为一次带时间戳的写入。这是墓碑不可省的核心依据（[Why §3.60](Why.md#360-增量拉取看不到删除)）。

**需要传播删除的只有 `playlists` / `playlist_items` / `settings` 三张表**。播放历史与星级评分不做跨设备删除（§2.10、§2.14），它们的删除是本机物理删除，对端不受影响。

### 播放列表合并：不需要「覆盖 / 不覆盖 / 融合」三选一

**加了条目墓碑之后，合并变成了确定性的自动操作**，三选一退化成粗糙的替代品——用户真正想要的是"这几首我不要"，不是"整个列表我要哪一份"。

**合并规则（对所有 `playlist_items` 按 `uid` 做）：**

```text
对端有、本机没有      → 插入
两边都有              → 按 (updated_at, updated_by) 取大的，整行替换
```

就这两条。**`deleted_at` 不是需要单独判断的东西**，它随整行一起被 last-write-wins。

**顺序无关是取消三选一的前提**：PC `[A,B,C]` 与手机 `[A,C,D]`（手机有 `B` 的墓碑）无论谁先拉，结果完全一致。见 [Why §3.56](Why.md#356-不需要三选一)。

### 同步结果的三种提示：Toast / 浮窗 / 持久横幅

**没变化时也得让用户知道同步确实跑过了**，但不同结果该用不同强度的提示。

| 结果 | 提示形式 | 消失方式 | 依据 |
| --- | --- | --- | --- |
| 成功，**有变化** | 浮窗（条目列表 + 勾选框） | 用户手动关 | 需要用户决策 |
| 成功，**无变化** | Toast「同步完成，无变化」 | 3 秒自动 | 无需决策，只是确认收到了指令 |
| **失败** | 顶部持久横幅 + 「重试」按钮 | 重试成功或用户手动关 | 见下 |

**失败绝不能用 Toast**：Toast 三秒后消失，用户回来看到界面一切正常，会以为数据同步了。

**Toast 只给"手动同步"用**，自动同步在无变化时静默，只更新 `sync_state.last_sync_at`；一天几十条「同步成功」会让用户学会无视所有提示。

**文案用「同步完成，无变化」**：同步的不止播放列表；"无变化"三个字直接回答"到底更新了什么"。

展开见 [Why §3.57](Why.md#357-失败绝不能用-toast)。

### 设置页：上一次同步的分项报告

Toast 和浮窗都会消失，但用户需要一个随时能查的地方——**设置里的同步页面，不是常驻主页的横幅**。页面顶部一行摘要，下面可展开分项明细：

```text
上次同步：<时刻>（手动）· 成功

设置        ✅ 成功     接收 3 项，发送 1 项
播放列表    ✅ 成功     接收 2 项，发送 4 项
评分        ✅ 无变化
播放历史    ✅ 成功     接收 40 项，发送 12 项
汇总        ✅ 成功     接收 66 项，发送 15 项
```

失败时对应那行变成「❌ 失败 · HTTP 507 Insufficient Storage」，并保留「重试」按钮。数据来自 `sync_runs` / `sync_run_items` 两张表（§2.12），不参与同步、只存最近 20 次。

**失败要精确到分类**："同步失败"没法排查，分类后用户至少知道该改哪件事。

### 同步结果浮窗：勾选框就是墓碑的写入口

浮窗**只在确实有变化时**出现，**只列新增的曲目和被移除的曲目**（不列整个列表——300 首全列出来等于没列表）。

浮窗里每一项带勾选框，默认勾选状态是：

| 类别 | 默认 | 取消勾选的含义 |
| --- | --- | --- |
| 新增曲目（对端有、本机没有） | ✅ 勾选（加入） | 本机不要这首 → **写墓碑** |
| 被移除曲目（对端删除） | ✅ 勾选（移除） | 本机保留这首 → **清墓碑** |

**这两个勾选框必须落成带时间戳的写，不能只"这次跳过"**：不插入的话，对端那条 `D` 还是"活着"的，下次同步又出现、每次都问一遍。反向也成立：重新勾选一条有墓碑的歌必须清掉墓碑，清墓碑本身也是带时间戳的写。这跟评分清除是同一条规则——**"没有"也必须是一次显式的、带时间戳的写**（[Why §3.58](Why.md#358-勾选框必须落成带时间戳的写)）。

### 「清除所有播放列表的墓碑」：保留，但必须二次确认

这个设置项保留，给用户"抛弃前嫌、重头再来"的权利。**但它有真实的破坏性**：PC 删了 B → 本机有 B 的墓碑 → PC 点了"清除墓碑" → 墓碑行被物理删除 → 之后与手机同步，手机说"我有 B"，B 回来了。

**所以必须有二次确认窗口**，并且说明后果是"这些被删掉的歌可能在下次同步时回来"。

**安全水位：加，但单设备时不设限。** 判定规则：

```text
有对端设备（devices 表里除本机外还有记录）：
    只清 deleted_at < min(所有设备的 last_sync_at) 的墓碑
没有对端设备：
    直接全清
```

**`devices.last_sync_at` 是"本机观测到的、该设备上次同步成功的时间"，不是那台设备自己写下的值**。这张表不同步（§8），每台机器各记各的。

单设备用户不存在"对端有 B"，全清是安全的。

此外还有一条**自动**的墓碑回收规则：`deleted_at` 早于 90 天、且所有已知设备都已同步过该时间点的墓碑物理删除，与手动按钮是两回事，这里应该添加设置项，用户可手动选择开启或关闭这条规则（默认开启）。

展开见 [Why §3.59](Why.md#359-清墓碑必须二次确认)。

### 设置的冲突：仍然只给"覆盖 / 不覆盖"

设置的标识就是 `key`，不存在"两个同名设置"，所以合并没有意义，只在真冲突时问用户。**判据和播放列表一样**：

```text
真冲突  ⇔  本地.updated_at > 对端.last_sync_at
       且 远端.updated_at > 本地.last_sync_at
```

只有一边改过就静默取那一边，不问。

**同名但 uid 不同的播放列表不构成冲突**：按 uid 合并的结果就是两个同名列表并存，用户去改个名就行，不需要"重名检测"。

### 字段级同步语义：`rating`

星级评分存在独立的 `track_ratings` 表里（§2.14），键是 `fingerprint`。规则是**新覆盖旧**（last-write-wins），包括**清除评分**：

| 操作 | 结果 |
| --- | --- |
| PC 评 3 星（t=200） | 手机同步到 3 星 |
| 手机改 4 星（t=300） | PC 同步到 4 星 |
| PC 清除评分（t=400，写 `rating = 0`） | 手机也变成未评分 |

最后一条是关键：清除评分仍是一次**带时间戳的写**（`rating = 0`），所以它正常传播。**不要**把"值为空"实现成"不参与同步"。

**用 0 表示未评分，不用 `NULL`**，见 [Why §3.45](Why.md#345-评分用-0-而不是-null-表示未评分)：行不存在是"这台设备从没评过"，`rating = 0` 是"用户明确取消了评分"，必须传播。

**换版本会丢评分**：评分挂在 `fingerprint` 上，这是有意的设计。

### 墓碑回收

**对 `playlists` / `playlist_items` / `settings` 三张表都适用**（曲库不同步，`tracks` 上没有 `deleted_at`，删歌就是 `DELETE` 行）。判据同上，需要读 `devices.last_sync_at`。

---

## 8. 表清单

| 表 | 用途 | 同步 | 说明 |
| --- | --- | --- | --- |
| `meta` | 键值元信息 | 部分 | `device_id` 不同步 |
| `devices` | 对端设备 | 否 | 本机视角的观测值；同步会互相覆盖 `last_sync_at` |
| `artists` | 艺术家 | **否** | 本机扫描缓存，不是同步实体 |
| `albums` | 专辑 | **否** | 本机扫描缓存 |
| `tracks` | 曲目 | **否** | 本机扫描缓存；`fingerprint`/`work_key` 两端各算各的也能一致 |
| `track_files` | 曲目的本地文件 | 否 | 设备本地；一首曲目可对应多个文件 |
| `library_folders` | 音乐文件夹的勾选状态 | 否 | 设备本地；只存显式设置过的节点，生效状态按最长前缀匹配算（§2.8.1.1） |
| `track_artists` | 曲目-艺术家关系 | 否 | 随曲目，本机派生 |
| `track_ratings` | 星级评分 | 是 | 稳定键 `fingerprint`；曲库不同步但它必须同步 |
| `playlists` | 播放列表 | 是 | 稳定键 `uid` |
| `playlist_items` | 列表条目 | 是 | 逐条同步；`order_key` 稀疏排序；条目墓碑；只登记 `track_id` 不存标签 |
| `playlist_item_sources` | 条目的本机路径 | 否 | 设备私有侧表；不进合并、不参与墓碑 |
| `settings` | 设置 | 按 `scope` | `device` 的不走同步 |
| `play_queue` | 播放队列 | 否 | 设备本地；只登记 `track_id` 不存标签 |
| `play_queue_sources` | 队列条目的本机路径 | 否 | 设备私有侧表；按条目 `uid` 关联 |
| `play_queue_meta` | 队列的标量状态 | 否 | 目前只有 `current_uid` |
| `play_history` | 播放历史 | 是 | 按 `uid` 去重；统计用快照兜底 |
| `play_stats` | 统计 | 是 | 主键 `(stats_key, device_id)`，两端永不撞行 |
| `stats_hidden` | 手动删除的汇总条目 | 是 | 键 `stats_key`；先于 `play_stats` 合并 |
| `v_stats` | 汇总视图（隐藏判定） | 否 | 派生视图，读 `play_stats` + `stats_hidden` |
| `tracks_search` | 搜索用归一化列 | 否 | 派生，可重建 |
| `sync_state` | 同步水位 | 否 | 设备本地 |
| `sync_runs` | 同步日志（每次一行） | 否 | 只留最近 20 次 |
| `sync_run_items` | 同步日志分项 | 否 | 随 `sync_runs` 级联删除 |

**注意「同步」那一栏打「是」的只有 7 张**：`track_ratings`、`playlists`、`playlist_items`、`settings`（仅 `shared` 部分）、`play_history`、`play_stats`、`stats_hidden`。其余全部是本机私有的缓存或状态，怎么删怎么重建都不影响对端。

---

## 9. 未定

- **Toast / 浮窗用现成组件库还是自建**：Qt Quick Controls 没有 Toast，自建一个不难，但有现成的可参考。留到写 UI 时一并决定。

已定的取舍都在正文各节末尾指向 [Why.md](Why.md) 的链接里，进度与版本归属在 [Todolist.md](Todolist.md) 与 [Roadmap.md](Roadmap.md)。
