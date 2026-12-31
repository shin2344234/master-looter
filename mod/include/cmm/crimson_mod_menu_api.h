#pragma once
#include <stdint.h>
#include <stddef.h>

// 统一公开 C API：基础控件、图表、Toast、音效、热键、字体与配置保存共用版本 1 函数表。
// Unified public C API: controls, charts, Toasts, audio, hotkeys, fonts and persistence share the version 1 table.
#ifdef __cplusplus
extern "C" {
#endif

// 稳定的版本协商入口；产品版本与接口 ABI 版本相互独立。
// Stable version negotiation entry point; product versions and API ABI versions are independent.

#ifdef CRIMSON_MOD_MENU_HOST_EXPORTS
#define CRIMSON_HOST_API __declspec(dllexport)
#else
#define CRIMSON_HOST_API
#endif

#define CRIMSON_MOD_MENU_API_VERSION_1 1u


// 版本保持 1；成功复制调用方容量内的完整成员，struct_size 返回实际写入字节数，多余尾部不写入。
// Version stays 1; success copies complete members within caller capacity, reports bytes written in struct_size and leaves extra tail bytes untouched.
// 至少容纳最初 24 项操作；未知版本、空指针、过小容量或不完整成员边界返回 0 且不写入。
// Capacity must fit the original 24 operations; unknown versions, null output, undersized buffers or partial member boundaries return 0 without writes.
// 调用前清零，按 struct_size 和非空指针检查新功能；函数指针仅在宿主加载期间有效。
// Zero before querying and check struct_size and nonnull pointers for new features; pointers are valid only while the host is loaded.
CRIMSON_HOST_API int CrimsonModMenu_GetApi(uint32_t api_version, void* out_api, uint32_t out_size);
// 宿主卸载入口，与模组功能表分开。
// Host unload entry point, separate from the mod operation table.
CRIMSON_HOST_API void CrimsonModMenu_Shutdown(void);
typedef int (*CrimsonModMenuGetApiFn)(uint32_t api_version, void* out_api, uint32_t out_size);

// 宿主（CrimsonModMenu.asi）与模组之间的 C ABI 接口定义头文件
// C ABI interface header between the host (CrimsonModMenu.asi) and mods

// 尚未发布的 v1 契约；正式发布后不兼容变化使用独立 v2 类型与适配器。
// Unreleased v1 contract; after release, incompatible changes require distinct v2 types and adapters.
#define CRIMSON_MOD_SETTINGS_ABI_VERSION 1u

// 单页设置项与单表数据行分别计数；表格单元格不占用设置项名额。
// Tab items and table data rows have separate limits; table cells do not consume item slots.
#define CRIMSON_TAB_MAX_ITEMS 16384u
#define CRIMSON_TABLE_MAX_ROWS 16384u
#define CRIMSON_TABLE_MAX_COLUMNS 8u

// 控件类型枚举
// Control type enum
typedef enum CrimsonControlType {
    CRIMSON_CONTROL_TOGGLE         = 0,  // 布尔开关（On/Off）
                                       // Boolean toggle (On/Off)
    CRIMSON_CONTROL_SLIDER         = 1,  // 滑动条（整数或浮点步进）
                                       // Slider (integer or float stepping)
    CRIMSON_CONTROL_DROPDOWN       = 2,  // 单选枚举切换
                                       // Single-choice dropdown
    CRIMSON_CONTROL_KEYBIND        = 3,  // 键盘按键绑定（仅接受键盘输入）
                                       // Keyboard keybind (keyboard input only)
    CRIMSON_CONTROL_BUTTON         = 4,  // 动作按钮
                                       // Action button
    CRIMSON_CONTROL_TEXT           = 5,  // 单行文本输入框
                                       // Single-line text input
    CRIMSON_CONTROL_COLOR          = 6,  // RGBA 颜色控件
                                       // RGBA color control
    CRIMSON_CONTROL_LONG_TEXT      = 7,  // 只读多行说明块
                                       // Read-only multi-line text block
    CRIMSON_CONTROL_ENUM_BUTTON    = 8,  // 枚举 + 动作按钮
                                       // Enum plus action button
    CRIMSON_CONTROL_NUMBER         = 9,  // 数字输入与步进控件
                                       // Number input with stepping
    CRIMSON_CONTROL_MULTILINE_TEXT = 10, // 多行文本输入框
                                       // Multi-line text input
    CRIMSON_CONTROL_DATE           = 11, // 日期控件（YYYY-MM-DD）
                                       // Date control (YYYY-MM-DD)
    CRIMSON_CONTROL_TIME           = 12, // 时间控件（HH:MM:SS）
                                       // Time control (HH:MM:SS)
    CRIMSON_CONTROL_GAMEPAD_BIND   = 13, // 手柄按键绑定（仅接受手柄输入，与键盘绑定互不兼容）
                                       // Gamepad button bind (gamepad input only, incompatible with keyboard binds)
    CRIMSON_CONTROL_CUSTOM_ROW     = 14, // 模组完全自绘配置行（宽度由宿主决定，高度可由模组实时调整）
                                       // Fully custom-drawn row (width host-decided, height adjustable by the mod at runtime)
    CRIMSON_CONTROL_EMPTY_ROW      = 15, // 空设置行 / 动作行（右侧无控件，类似空白动作按钮；可用于自定动作或排版间隔）
                                       // Empty setting row / action row (no right-side control, behaves like a blank action button)
    CRIMSON_CONTROL_REORDER_ITEM   = 16, // 排序项控件（原生支持上下移动调整次序与开关启用）
                                       // Reorder item control (native support for up/down ordering and toggle enable)
    CRIMSON_CONTROL_MULTI_SELECT   = 17, // 多选/复选组控件（INT 位掩码，点击展开原生复选子项）
                                       // Multi-select / checkbox group (INT bitmask, expands native checkbox sub-rows)
    CRIMSON_CONTROL_RANGE_SLIDER   = 18, // 范围双滑块控件（STRING "low,high"，使用游戏原生轨道与双游标）
                                       // Dual-thumb range slider (STRING "low,high", uses native gauge track and dual cursors)
    CRIMSON_CONTROL_PROGRESS_BAR   = 19, // 只读进度指示条（FLOAT 值落在 [min_value, max_value]，支持自定义填充文本与语义色调）
                                       // Read-only progress bar (FLOAT value in [min_value, max_value], supports custom overlay text and tone)
    CRIMSON_CONTROL_STATUS_BADGE   = 20, // 只读状态徽章（绿/黄/红/中性语义状态与自定义文本，适合诊断状态展示）
                                       // Read-only status badge (green/yellow/red/neutral semantic tone and custom text, ideal for diagnostics)
    CRIMSON_CONTROL_TABLE          = 21, // 结构化只读表格控件（表头 + 多行多列单元格）
                                       // Structured read-only table control (headers + multi-row multi-column cells)
    CRIMSON_CONTROL_FILE_PATH      = 22, // 文件浏览 / 文件夹选择 / 文件保存控件（游戏设置风格文件浏览器弹窗与覆盖确认）
                                       // File browse / folder select / file save control (game-settings-styled browser modal with overwrite prompt)
    // 全屏字体选择器；constraints.options 包含 Game 时提供游戏字体，值为 Auto、Game 或系统字体族名。
    // Full-screen font picker; include Game in constraints.options to offer game fonts; values are Auto, Game or system family names.
    CRIMSON_CONTROL_FONT          = 23,
    // RGB 颜色控件（COLOR，Alpha 固定为 255）
    // RGB color control (COLOR, alpha is fixed at 255)
    CRIMSON_CONTROL_COLOR_RGB      = 24
} CrimsonControlType;

// 状态徽章与进度条语义色调（对应游戏 cdcommon.css 语义色）
// Semantic tones for status badges and progress bars (matched to game cdcommon.css semantic colors)
typedef enum CrimsonStatusTone {
    CRIMSON_STATUS_NEUTRAL = 0, // 中性灰 (#acacac)
                                // Neutral gray (#acacac)
    CRIMSON_STATUS_OK      = 1, // 正常绿 (#31ba7e)
                                // Normal green (#31ba7e)
    CRIMSON_STATUS_WARNING = 2, // 警告/降级金黄 (#f9d598)
                                // Warning/degraded gold-yellow (#f9d598)
    CRIMSON_STATUS_ERROR   = 3, // 失败/错误红 (#d14d45)
                                // Failure/error red (#d14d45)
    // 纯文字徽章：不绘制状态圆点，数值按普通右栏文字显示；只新增枚举值，结构体布局与注册 ABI 保持不变。
    // Plain text badge: no status dot is drawn and the value renders as ordinary right-column text; only an enum value is
    // added, so struct layouts and the registration ABI stay unchanged. Older hosts show it as neutral with a dot.
    CRIMSON_STATUS_PLAIN   = 4
} CrimsonStatusTone;

// 文件浏览器模式（用于 CRIMSON_CONTROL_FILE_PATH）
// File browser dialog mode (for CRIMSON_CONTROL_FILE_PATH)
typedef enum CrimsonFileDialogMode {
    CRIMSON_FILE_OPEN          = 0, // 选择已有文件
                                    // Browse and open an existing file
    CRIMSON_FILE_SELECT_FOLDER = 1, // 选择文件夹
                                    // Select a folder
    CRIMSON_FILE_SAVE          = 2  // 保存文件（支持输入文件名及覆盖确认）
                                    // Save file (supports filename input and overwrite confirmation)
} CrimsonFileDialogMode;

// 设置值类型枚举
// Setting value type enum
typedef enum CrimsonSettingValueType {
    // 无值（未设置）
    // No value (unset)
    CRIMSON_VALUE_NONE   = 0,
    // 布尔值
    // Boolean value
    CRIMSON_VALUE_BOOL   = 1,
    // 32 位有符号整数
    // 32-bit signed integer
    CRIMSON_VALUE_INT    = 2,
    // 单精度浮点
    // Single-precision float
    CRIMSON_VALUE_FLOAT  = 3,
    // UTF-8 字符串
    // UTF-8 string
    CRIMSON_VALUE_STRING = 4,
    // RGBA 颜色
    // RGBA color
    CRIMSON_VALUE_COLOR  = 5
} CrimsonSettingValueType;

// RGBA 颜色（各分量取值 0-255）
// RGBA color (each channel 0-255)
typedef struct CrimsonColorRGBA {
    // 红色分量
    // Red channel
    uint8_t r;
    // 绿色分量
    // Green channel
    uint8_t g;
    // 蓝色分量
    // Blue channel
    uint8_t b;
    // 透明度分量
    // Alpha channel
    uint8_t a;
} CrimsonColorRGBA;

// 设置项数值（类型标签 + 联合体载荷）
// Setting item value (type tag + union payload)
typedef struct CrimsonSettingValue {
    // 值类型标签
    // Value type tag
    CrimsonSettingValueType type;
    union {
        uint8_t          bool_val;   // 0 或 1
                                     // 0 or 1
        // 32 位有符号整数
        // 32-bit signed integer
        int32_t          int_val;
        // 单精度浮点
        // Single-precision float
        float            float_val;
        const char*      str_val;    // UTF-8 字符串
                                     // UTF-8 string
        // RGBA 颜色值
        // RGBA color value
        CrimsonColorRGBA color_val;
    };
} CrimsonSettingValue;

// 按键录制类别；KEYBOARD 默认排除鼠标，GAMEPAD_BIND 仍仅接受手柄。
// Binding capture categories; KEYBOARD excludes mouse by default, and GAMEPAD_BIND remains gamepad-only.
typedef enum CrimsonBindingCategory {
    CRIMSON_BIND_LETTERS = 1u << 0,
    CRIMSON_BIND_DIGITS = 1u << 1,
    CRIMSON_BIND_FUNCTION = 1u << 2,
    CRIMSON_BIND_NAVIGATION = 1u << 3,
    CRIMSON_BIND_MODIFIERS = 1u << 4,
    CRIMSON_BIND_OTHER_KEYS = 1u << 5,
    CRIMSON_BIND_MOUSE = 1u << 6,
    CRIMSON_BIND_GAMEPAD = 1u << 7,
    CRIMSON_BIND_KEYBOARD = 0x3f,
    CRIMSON_BIND_ALL = 0xff
} CrimsonBindingCategory;

// 绑定过滤保留设置项 ABI 布局；列表由宿主复制，黑名单优先，空白名单表示不限制。
// Binding filters preserve the setting ABI layout; lists are copied, deny wins, and an empty allow list is unrestricted.
// 键鼠列表使用 Win32 VK；手柄列表使用单个 XInput 位或扳机 bit16/17，组合键的每个成员必须允许。
// Keyboard/mouse lists use Win32 VK; gamepad lists use individual XInput bits or trigger bits 16/17, and every chord member must pass.
// 键盘组合按主键筛选；Esc 取消、Delete/Back 清除仍为录制保留操作。
// Keyboard combinations filter their main key; Esc cancel and Delete/Back clear remain reserved capture operations.
typedef struct CrimsonBindingFilter {
    uint32_t struct_size;
    uint32_t categories;
    const uint32_t* allow_codes;
    uint32_t allow_count;
    const uint32_t* deny_codes;
    uint32_t deny_count;
} CrimsonBindingFilter;

// 大型下拉列表的 UTF-8 字节总数不含结尾的空字符。此限制不改变 v1 布局。
// Large dropdowns only. Total UTF-8 label bytes exclude NUL terminators. No v1 layout change.
#define CRIMSON_DROPDOWN_MAX_OPTIONS 16384u
#define CRIMSON_DROPDOWN_MAX_LABEL_BYTES (2u * 1024u * 1024u)

// 控件约束
// Control constraints
typedef struct CrimsonSettingConstraints {
    // 数值范围（用于 SLIDER 与 NUMBER）
    // Numeric range (for SLIDER and NUMBER)
    // 最小值
    // Minimum value
    float       min_value;
    // 最大值
    // Maximum value
    float       max_value;
    // 步进值
    // Step value
    float       step;
    uint8_t     is_integer;         // 1 为整数，0 为浮点
                                    // 1 = integer, 0 = float
    const char* value_format;       // 可选格式，如 "%.2f" 或 "%d%%"
                                    // Optional format, e.g. "%.2f" or "%d%%"

    // 枚举选项（用于 DROPDOWN 与 ENUM_BUTTON）
    // Enum options (for DROPDOWN or ENUM_BUTTON)
    const char* const* options;     // 已按当前 lang_code 本地化的 UTF-8 选项数组
                                    // UTF-8 option array already localized for the current lang_code
    // DROPDOWN 超过 256 项时使用可搜索列表，回调仍返回原始的零基下标。
    // Above 256 entries DROPDOWN opens a searchable list. Values remain original zero-based indices.
    // 旧宿主和其他控件仍以 256 项为限。大列表的上限见 CRIMSON_DROPDOWN_MAX_OPTIONS。
    // Older hosts and other controls retain the 256 limit. See CRIMSON_DROPDOWN_MAX_OPTIONS.
    uint32_t           option_count;

    // 文本约束（用于 TEXT 与 MULTILINE_TEXT）
    // Text constraints (for TEXT or MULTILINE_TEXT)
    // 最大长度（字符数）
    // Max length in characters
    uint32_t    max_length;
    // 占位提示文本
    // Placeholder text
    const char* placeholder;

    // 按钮文案（用于 BUTTON 与 ENUM_BUTTON）
    // Button text (for BUTTON or ENUM_BUTTON)
    const char* button_text;

    // 自绘行初始高度（用于 CUSTOM_ROW，虚拟 1080p 像素，<=0 时默认 64）
    // Initial custom row height (for CUSTOM_ROW, virtual 1080p pixels, defaults to 64 when <= 0)
    float       custom_height;

    // 排序项约束（用于 REORDER_ITEM）
    // Reorder item constraints (for REORDER_ITEM)
    // 当前排序索引（0 起始）
    // Current order index (0-based)
    int32_t     order_index;
    // 列表总项数（用于显示例如 1/3 并限制上下边界）
    // Total items in list (used to display e.g. 1/3 and clamp bounds)
    int32_t     order_total;

    // 按钮确认弹窗属性（用于 BUTTON：当 confirm_message 非空时，点击先弹出原生风格确认框）
    // Button confirmation modal properties (for BUTTON: when confirm_message is non-empty, clicking opens a native confirm prompt first)
    const char* confirm_title;      // 可选确认框标题（为空时回退使用按钮项标题）
                                    // Optional confirm modal title (falls back to item title when empty)
    const char* confirm_message;    // 确认框提示正文（非空时启用确认弹窗）
                                    // Confirm modal prompt body (enables the confirm modal when non-empty)
    const char* confirm_yes_text;   // 自定义“是/确认”按钮文案（为空时使用本地化 Confirm）
                                    // Custom Yes/Confirm button label (uses localized Confirm when empty)
    const char* confirm_no_text;    // 自定义“否/取消”按钮文案（为空时使用本地化 Cancel）
                                    // Custom No/Cancel button label (uses localized Cancel when empty)

    // 状态徽章与进度条约束（用于 PROGRESS_BAR / STATUS_BADGE）
    // Status badge and progress bar constraints (for PROGRESS_BAR / STATUS_BADGE)
    int32_t     status_tone;        // CrimsonStatusTone（0=中性, 1=绿/正常, 2=黄/降级, 3=红/失败）
                                    // CrimsonStatusTone (0=neutral, 1=green/ok, 2=yellow/warning, 3=red/error)
    const char* overlay_text;       // 可选覆盖/填充文本（为空时进度条默认显示百分比，徽章显示 current_value.str_val）
                                    // Optional overlay/fill text (progress bar defaults to percentage; badge defaults to current_value.str_val)

    // 表格数据约束（用于 TABLE）
    // Table data constraints (for TABLE)
    const char* const* table_headers;      // 列标题数组（UTF-8）
                                           // Column header array (UTF-8)
    uint32_t           table_column_count; // 列数（上限 8）
                                           // Column count (capped at 8)
    const char* const* table_cells;        // 按行优先展开的单元格数组（大小 = table_row_count * table_column_count）
                                           // Row-major flat cell array (size = table_row_count * table_column_count)
    uint32_t           table_row_count;    // 行数（上限 CRIMSON_TABLE_MAX_ROWS，超限拒绝）
                                           // Row count (up to CRIMSON_TABLE_MAX_ROWS; larger tables are rejected)

    // 文件浏览/保存约束（用于 FILE_PATH）
    // File browser / save constraints (for FILE_PATH)
    uint8_t     file_dialog_mode;   // CrimsonFileDialogMode（0=打开文件, 1=选择文件夹, 2=保存文件）
                                    // CrimsonFileDialogMode (0=open file, 1=select folder, 2=save file)
    uint8_t     confirm_overwrite;  // 保存模式下覆盖已有文件时是否弹窗确认（0 表示默认在保存模式启用确认；显式 2 表示跳过确认）
                                    // Whether to prompt on overwrite in save mode (0 = prompt by default in save mode; 1 = prompt; 2 = skip prompt)
    uint8_t     file_reserved[2];   // 对齐保留字节
                                    // Alignment padding bytes
    const char* file_filter;        // 分号分隔的扩展名过滤，如 ".ini;.json"（为空则显示全部文件）
                                    // Semicolon-separated extension filter, e.g. ".ini;.json" (empty shows all files)
    const char* initial_directory;  // 可选初始浏览目录（UTF-8）
                                    // Optional initial browse directory (UTF-8)
} CrimsonSettingConstraints;

// 单个设置项定义（由模组按宿主传入的 lang_code 动态返回本地化文本）
// Single setting item definition (the mod returns localized text based on the host-provided lang_code)
typedef struct CrimsonModSettingItem {
    const char*               key;          // 唯一键，如 "RouteEnabled"
                                          // Unique key, e.g. "RouteEnabled"
    const char*               title;        // 已本地化的 UTF-8 标题
                                          // Localized UTF-8 title
    const char*               description;  // 已本地化的 UTF-8 说明或 LONG_TEXT 正文
                                          // Localized UTF-8 description, or LONG_TEXT body
    // 控件类型
    // Control type
    CrimsonControlType        control_type;
    // 默认值（恢复默认时使用）
    // Default value (used when resetting to defaults)
    CrimsonSettingValue       default_value;
    // 当前值
    // Current value
    CrimsonSettingValue       current_value;
    // 控件约束
    // Control constraints
    CrimsonSettingConstraints constraints;
    uint8_t                   read_only;    // 1 为只读，不参与恢复默认；CUSTOM_ROW 同时跳过焦点及输入、进入和退出回调
                                          // 1 = read-only, excluded from reset; CUSTOM_ROW also skips focus, input, enter and exit callbacks
    uint8_t                   hidden;       // 1 为隐藏（不渲染且跳过焦点）
                                          // 1 = hidden (not rendered, skipped for focus)
    // 重启标记复用首个保留字节；零初始化后设置为 1，保存更改后提示重启游戏。
    // The restart flag reuses the first reserved byte; set to 1 after zero initialization to request a game restart notice on saving changes.
    union {
        // 保留旧名称与二进制布局；第二字节保持为零。
        // Preserve the legacy name and binary layout; keep the second byte zero.
        uint8_t               reserved[2];
        uint8_t               requires_restart;
    };
} CrimsonModSettingItem;

// 设置分组
// Setting section (group)
typedef struct CrimsonModSection {
    // 分组唯一键
    // Section unique key
    const char*                  key;
    const char*                  title;      // 已本地化的 UTF-8 分组标题
                                            // Localized UTF-8 section title
    // 分组内的设置项数组
    // Setting item array in this section
    const CrimsonModSettingItem* items;
    // 设置项数量
    // Setting item count
    uint32_t                     item_count;
    // 是否允许折叠/展开该分组（0 = 固定展开，1 = 可折叠）
    // Whether this section can be collapsed/expanded (0 = always expanded, 1 = collapsible)
    uint8_t                      collapsible;
    // 初始是否默认折叠（仅 collapsible = 1 时生效）
    // Whether collapsed by default (effective only when collapsible = 1)
    uint8_t                      default_collapsed;
    // 对齐保留字节
    // Alignment padding bytes
    uint8_t                      sec_reserved[2];
} CrimsonModSection;

// 页签描述符（打开模组时按需请求）
// Tab descriptor (requested on demand when a mod is opened)
typedef struct CrimsonModTabDescriptor {
    // 页签唯一键
    // Tab unique key
    const char* key;
    const char* title;                      // 已本地化的 UTF-8 页签标题
                                            // Localized UTF-8 tab title
} CrimsonModTabDescriptor;

// 页签列表
// Tab list
typedef struct CrimsonModTabList {
    // 页签描述符数组
    // Tab descriptor array
    const CrimsonModTabDescriptor* tabs;
    // 页签数量
    // Tab count
    uint32_t                       tab_count;
} CrimsonModTabList;

// 单个页签的设置内容（切换页签或刷新时按需请求）
// Single tab's setting content (requested on demand when switching tabs or refreshing)
typedef struct CrimsonModTabContent {
    // 分组数组
    // Section array
    const CrimsonModSection* sections;
    // 分组数量
    // Section count
    uint32_t                 section_count;
} CrimsonModTabContent;

// 模组基础信息（打开主菜单或切换语言时请求）
// Mod basic info (requested when opening the main menu or switching language)
typedef struct CrimsonModInfo {
    const char* mod_name;                   // 已本地化的模组名称
                                            // Localized mod name
    const char* mod_description;            // 已本地化的模组简介
                                            // Localized mod description
} CrimsonModInfo;

// 可选的模组主页信息
// Optional mod homepage info
typedef struct CrimsonModHomepage {
    const char* title;                      // 主页标题
                                            // Homepage title
    const char* summary;                    // 主页正文说明
                                            // Homepage body text
    const char* author;                     // 可选覆盖作者
                                            // Optional author override
    const char* version;                    // 可选覆盖版本
                                            // Optional version override
    // 可选外部主页网址；填写完整 HTTP 或 HTTPS 地址，空指针或空串不显示浏览器入口。
    // Optional external homepage URL; use a full HTTP or HTTPS address, or leave null or empty to hide the browser action.
    const char* url;
} CrimsonModHomepage;

// 完整配置保存快照条目（用户请求保存时一次性下发全量配置项）
// Full config snapshot entry (all setting items are sent at once when the user requests a save)
typedef struct CrimsonModConfigEntry {
    // 所属页签键
    // Owning tab key
    const char*         tab_key;
    // 所属设置项键
    // Owning item key
    const char*         item_key;
    // 保存的值
    // Saved value
    CrimsonSettingValue value;
} CrimsonModConfigEntry;

// 自绘行与第三层自定义页面共享的绘制上下文（1920x1080 虚拟坐标系）
// Shared render context for custom rows and third-level custom pages (1920x1080 virtual coordinate system)
typedef struct CrimsonCustomRenderContext {
    void*       d2d1_render_target;         // Direct2D 渲染目标，类型为 ID2D1RenderTarget*。
                                            // ID2D1RenderTarget*
    void*       dwrite_factory;             // DirectWrite 工厂，类型为 IDWriteFactory*。
                                            // IDWriteFactory*
    // 裁剪/绘制区域左边界
    // Left edge of the draw region
    float       left;
    // 上边界
    // Top edge
    float       top;
    // 右边界
    // Right edge
    float       right;
    // 下边界
    // Bottom edge
    float       bottom;
    // 鼠标 X 坐标
    // Mouse X position
    float       mouse_x;
    // 鼠标 Y 坐标
    // Mouse Y position
    float       mouse_y;
    // 当前是否获得焦点
    // Whether currently focused
    int         focused;
    // 当前是否被悬停
    // Whether currently hovered
    int         hovered;
    int         input_device;               // 输入设备：0 为键鼠，1 为手柄。
                                            // 0 = KeyboardMouse, 1 = Gamepad
    // 当前语言代码（如 "zho-cn"）
    // Current language code (e.g. "zho-cn")
    const char* lang_code;
} CrimsonCustomRenderContext;

// 自定义页面收到的原始输入事件类型
// Raw input event kinds delivered to custom pages
typedef enum CrimsonCustomInputKind {
    // 导航动作（由手柄摇杆/方向键合成）
    // Navigation action (synthesized from gamepad stick/dpad)
    CRIMSON_INPUT_ACTION         = 0,
    // 键盘按键按下
    // Keyboard key down
    CRIMSON_INPUT_KEY_DOWN       = 1,
    // 键盘按键抬起
    // Keyboard key up
    CRIMSON_INPUT_KEY_UP         = 2,
    // Unicode 字符输入
    // Unicode character input
    CRIMSON_INPUT_CHAR           = 3,
    // 鼠标移动
    // Mouse move
    CRIMSON_INPUT_MOUSE_MOVE     = 4,
    // 鼠标按键按下
    // Mouse button down
    CRIMSON_INPUT_MOUSE_DOWN     = 5,
    // 鼠标按键抬起
    // Mouse button up
    CRIMSON_INPUT_MOUSE_UP       = 6,
    // 鼠标滚轮滚动
    // Mouse wheel scroll
    CRIMSON_INPUT_MOUSE_WHEEL    = 7,
    // 手柄数字按钮按下
    // Gamepad digital button press
    CRIMSON_INPUT_GAMEPAD_BUTTON = 8,
    // 手柄摇杆轴变化
    // Gamepad axis movement
    CRIMSON_INPUT_GAMEPAD_AXIS   = 9
} CrimsonCustomInputKind;

// 归一化导航动作（键盘与手柄统一映射到该枚举）
// Normalized navigation actions (keyboard and gamepad both map onto this enum)
typedef enum CrimsonCustomNavAction {
    // 无动作
    // No action
    CRIMSON_NAV_NONE     = 0,
    // 上
    // Up
    CRIMSON_NAV_UP       = 1,
    // 下
    // Down
    CRIMSON_NAV_DOWN     = 2,
    // 左
    // Left
    CRIMSON_NAV_LEFT     = 3,
    // 右
    // Right
    CRIMSON_NAV_RIGHT    = 4,
    // 激活/确认
    // Activate or confirm
    CRIMSON_NAV_ACTIVATE = 5,
    // 返回
    // Back
    CRIMSON_NAV_BACK     = 6,
    // 恢复默认
    // Reset to defaults
    CRIMSON_NAV_RESET    = 7,
    // 保存
    // Save
    CRIMSON_NAV_SAVE     = 8,
    // 上一个页签
    // Previous tab
    CRIMSON_NAV_PREV_TAB = 9,
    // 下一个页签
    // Next tab
    CRIMSON_NAV_NEXT_TAB = 10
} CrimsonCustomNavAction;

// 自定义页面输入事件
// Custom page input event
typedef struct CrimsonCustomInputEvent {
    // 事件类型
    // Event kind
    CrimsonCustomInputKind kind;
    // 归一化导航动作（kind == CRIMSON_INPUT_ACTION 时有效）
    // Normalized nav action (valid when kind == CRIMSON_INPUT_ACTION)
    CrimsonCustomNavAction action;
    uint32_t               key_code;        // 键盘 VK 或手柄 XINPUT_GAMEPAD_* 掩码
                                           // Keyboard VK or gamepad XINPUT_GAMEPAD_* mask
    uint32_t               char_code;       // Unicode 字符码点（CRIMSON_INPUT_CHAR）
                                           // Unicode code point (CRIMSON_INPUT_CHAR)
    int                    mouse_button;    // 0=无, 1=左键, 2=右键, 3=中键
                                           // 0=none, 1=left, 2=right, 3=middle
    // 鼠标 X 坐标
    // Mouse X position
    float                  mouse_x;
    // 鼠标 Y 坐标
    // Mouse Y position
    float                  mouse_y;
    // 滚轮滚动量
    // Wheel delta
    float                  wheel_delta;
    float                  axis_lx;         // 手柄左摇杆 X [-1, 1]
                                           // Gamepad left stick X [-1, 1]
    float                  axis_ly;         // 手柄左摇杆 Y [-1, 1]
                                           // Gamepad left stick Y [-1, 1]
} CrimsonCustomInputEvent;

// 第三层完全自绘页面回调集合
// Callback set for a third-level fully custom-drawn page
typedef struct CrimsonModCustomPageCallbacks {
    // 页面进入时调用
    // Called when the page is entered
    void (*on_enter)(const char* page_id, void* user_data);
    // 每帧渲染时调用
    // Called every frame to render
    void (*on_render)(const char* page_id, const CrimsonCustomRenderContext* ctx, void* user_data);
    // 输入事件分发，返回非 0 表示事件已被消费
    // Input dispatch; return non-zero if the event was consumed
    int  (*on_input)(const char* page_id, const CrimsonCustomInputEvent* ev, void* user_data);
    // 页面退出时调用
    // Called when the page is exited
    void (*on_exit)(const char* page_id, void* user_data);
} CrimsonModCustomPageCallbacks;

// 当前屏幕上可见配置项信息（由主表 get_visible_items 返回）
// Info about a setting item currently visible on screen (returned by get_visible_items in the main table)
// tab_key 与 item_key 指向菜单持有的只读字符串，调用返回后、跨帧及在任意线程上都保持有效，直到该 mod_id 被注销；坐标与标志是所查询帧的拷贝
// tab_key and item_key point to read-only strings owned by the menu; they stay valid after the call returns, across
// frames and on any thread, until that mod_id is unregistered. Coordinates and flags are a copy of the frame queried.
typedef struct CrimsonVisibleItemInfo {
    // 所属页签键
    // Owning tab key
    const char* tab_key;
    // 设置项键
    // Item key
    const char* item_key;
    // 屏幕顶部坐标（虚拟 1080p）
    // Top edge on screen (virtual 1080p)
    float       top;
    // 屏幕底部坐标（虚拟 1080p）
    // Bottom edge on screen (virtual 1080p)
    float       bottom;
    // 是否为当前焦点项
    // Whether it is the focused item
    uint8_t     is_focused;
    // 是否被鼠标悬停
    // Whether it is hovered by the mouse
    uint8_t     is_hovered;
    // 保留字节，用于结构体对齐
    // Reserved bytes for struct alignment
    uint8_t     reserved[2];
} CrimsonVisibleItemInfo;

// 游戏叠加层绘制上下文（每帧直接绘制到游戏画面，不接管键鼠手柄输入）
// Game overlay render context (drawn onto the game frame every frame; no keyboard/mouse/gamepad capture)
typedef struct CrimsonOverlayRenderContext {
    void*          d2d1_render_target;             // 旧绘制槽位，命令叠加层始终收到空指针。
                                                   // Reserved legacy drawing field, always null on command overlays.
    void*          dwrite_factory;                 // 旧字体工厂槽位，命令叠加层始终收到空指针。
                                                   // Reserved legacy font factory field, always null on command overlays.
    float          width;                          // 屏幕宽度（像素）
                                                   // Screen width in pixels
    float          height;                         // 屏幕高度（像素）
                                                   // Screen height in pixels
    int            menu_open;                      // 1 表示 Mod Menu 当前处于打开状态（Mod Menu 始终绘制在最顶层）
                                                   // 1 = the Mod Menu is currently open (the Mod Menu always draws on the topmost layer)
    int            hdr_mode;                       // 色彩模式：0=SDR, 1=scRGB (FP16), 2=HDR10 PQ (10-bit)
                                                   // Color mode: 0=SDR, 1=scRGB (FP16), 2=HDR10 PQ (10-bit)
    float          paper_white_nits;               // HDR 参考白电平亮度（nits，如 200.0f - 500.0f）
                                                   // HDR reference paper white luminance (nits, e.g. 200.0f - 500.0f)
    void*          font_collection;                // 旧字体集槽位，命令叠加层始终收到空指针。
                                                   // Reserved legacy font collection field, always null on command overlays.
    const wchar_t* font_family_name;               // 当前激活语言推荐的游戏字体族名称
                                                   // Recommended game font family name for the current active language
} CrimsonOverlayRenderContext;

// 文本绘制可选扩展参数（全零初始化时使用默认配置）
// Optional extended text drawing parameters (zero-initialization uses default styling)
//
// 版本化说明 / Versioning:
// struct_size 是首字段，调用方必须填入 sizeof(CrimsonDrawTextParams)，宿主按它与字段偏移守卫读取各字段。
// struct_size is the first field; callers must fill sizeof(CrimsonDrawTextParams), and the host guards every
// field read by it and the field offset.
// 早期版本没有 struct_size：布局为 40 字节且 font_size 位于偏移 0（CRIMSON_DRAW_TEXT_PARAMS_LEGACY_BYTES）。
// 宿主通过首个 uint32 是否落进合理的 struct_size 窗口探测旧版调用方——旧调用方该位置是 font_size 的浮点位模式
// （0、负数或任何 >=1 字号的 >=0x3F800000），绝不会落进窗口；旧版调用方按旧布局读取，新增尾字段视为不存在。
// Early versions had no struct_size: a 40-byte layout with font_size at offset 0
// (CRIMSON_DRAW_TEXT_PARAMS_LEGACY_BYTES). The host probes legacy callers by whether the first uint32 falls
// inside a plausible struct-size window — a legacy caller's first word is the font_size float bit pattern
// (0, negative, or >=0x3F800000 for any size >= 1), which never lands inside the window. Legacy callers are
// read by the legacy layout and the new tail fields are treated as absent.
typedef struct CrimsonDrawTextParams {
    // 调用方填入 sizeof(CrimsonDrawTextParams)；宿主按它决定可读字段。
    // The caller fills in sizeof(CrimsonDrawTextParams); the host uses it to decide which fields it may read.
    uint32_t                struct_size;
    // 字号（<=0 时默认 18.0f，对齐 tabbar/keyguide 原生字号）
    // Font size (<=0 defaults to 18.0f, aligned with tabbar/keyguide native size)
    float                   font_size;
    // 文字颜色（NULL 时默认纯白 #ffffff）
    // Text color (NULL defaults to pure white #ffffff)
    const CrimsonColorRGBA* color;
    // 是否开启投影（1=开启 2px #181818 原生阴影，0=关闭阴影）
    // Whether to enable shadow (1=enable 2px #181818 native shadow, 0=disable shadow)
    int                     shadowed;
    // 水平对齐：0=左对齐 (Leading), 1=居中 (Center), 2=右对齐 (Trailing)
    // Horizontal alignment: 0=Leading/Left, 1=Center, 2=Trailing/Right
    int                     text_alignment;
    // 垂直对齐：0=顶对齐 (Near), 1=居中 (Center), 2=底对齐 (Far)
    // Vertical alignment: 0=Near/Top, 1=Center, 2=Far/Bottom
    int                     paragraph_alignment;
    // 可选自定义字体族名称（NULL 时自动绑定游戏原生提取字体）
    // Optional custom font family name (NULL auto-binds extracted game font)
    const wchar_t*          custom_font_family;
    // 以下尾字段按 struct_size 守卫读取：不具备这些字段的旧版调用方被宿主视为全零。
    // The tail fields below are read behind struct_size guards; the host treats legacy callers without them
    // as all zero.
    // 非零时字形按合成加粗栅格化（FreeTypeOutline embolden，强度约 1/24 em）；不改变 advance 与度量。
    // When non-zero, glyphs are rasterized with synthetic bold (FreeType outline embolden, strength about
    // 1/24 em); advances and reported metrics are unchanged.
    uint32_t                bold;
    // 矢量描边宽度（逻辑像素，按绘制变换缩放到设备像素）；>0 时在填充之外叠加一层指定颜色的描边，
    // <=0 或非有限值表示不描边。描边半径上限为 16 个设备像素。
    // Vector stroke width in logical pixels (scaled to device pixels by the draw transform); when > 0 a stroke
    // of the given color is drawn in addition to the fill. <= 0 or a non-finite value disables the stroke.
    // The stroke radius is capped at 16 device pixels.
    float                   stroke_width;
    // 描边颜色；仅在 stroke_width > 0 时读取。
    // Stroke color; read only when stroke_width > 0.
    CrimsonColorRGBA        stroke_color;
    // 对齐保留字节：把 no_wrap 推到旧版 sizeof（56）之外，确保旧调用方的 struct_size 守卫不会覆盖它，
    // 旧调用方该位置的填充字节内容不确定，不能被当作字段读取。
    // Alignment padding: pushes no_wrap past the previous sizeof (56) so an older caller's struct_size
    // guard never covers it — the padding bytes at that offset in an older caller's block are
    // indeterminate and must not be read as a field.
    uint32_t                reserved;
    // 换行模式：0 = 在给定宽度内自动换行（Wrap，默认，保持现有行为）；非 0 = 不换行（NoWrap），
    // 超出宽度的文本保持在一行内并被裁剪。绘制与 measure_text 度量使用同一模式，两者不会不一致。
    // Wrapping mode: 0 wraps inside the given width (Wrap, the default, preserving current behavior);
    // non-zero disables wrapping (NoWrap) and keeps overflow on a single clipped line. Drawing and
    // measure_text use the same mode, so the two never disagree.
    uint32_t                no_wrap;
} CrimsonDrawTextParams;

// 先检查字段边界再读成员，适用于较短或较早的参数块；仅对首字段为 struct_size 的新版布局调用方有意义，
// 旧版布局调用方须先由宿主按旧版探测规则识别。
// Check the field boundary before reading a member, including shorter or older parameter blocks; only meaningful
// for callers on the versioned layout (struct_size as the first field) — legacy-layout callers must first be
// recognized by the host's legacy probe.
#define CRIMSON_TEXT_PARAMS_HAS(params, member) \
    ((params) != 0 && (params)->struct_size >= offsetof(CrimsonDrawTextParams, member) + sizeof((params)->member))

// 无 struct_size 的早期布局字节数（font_size 位于偏移 0），宿主旧版探测以此为窗口下界。
// Byte size of the early layout without struct_size (font_size at offset 0); the host's legacy probe uses it as
// the window's lower bound.
#define CRIMSON_DRAW_TEXT_PARAMS_LEGACY_BYTES 40u

// 精确文字度量结果：由宿主排版结果填入，不是估算。
// Exact text metrics filled from the host layout, never an estimate.
// width 为含尾随空白的排版宽度，height 为排版高度，line_count 为换行后的行数。
// width is the laid-out width including trailing whitespace, height is the laid-out height and line_count the
// number of lines after wrapping.
typedef struct CrimsonTextMetrics {
    // 调用方填入 sizeof(CrimsonTextMetrics)；宿主按它决定可写字段。
    // The caller fills in sizeof(CrimsonTextMetrics); the host uses it to decide which fields it may write.
    uint32_t struct_size;
    float width;
    float height;
    uint32_t line_count;
} CrimsonTextMetrics;

// 叠加层每帧绘制回调签名
// Per-frame overlay layer render callback signature
typedef void (*CrimsonModOverlayRenderFn)(const char* layer_id, const CrimsonOverlayRenderContext* ctx, void* user_data);

// 模组 -> 宿主 按需查询与事件回调（宿主会在回调返回前深拷贝所有字符串与结构体）
// Mod -> host on-demand query and event callbacks (the host deep-copies all strings and structs before a callback returns)
// 查询模组基础信息，返回非 0 表示成功
// Query mod basic info; return non-zero on success
typedef int  (*CrimsonModGetInfoFn)(const char* lang_code, CrimsonModInfo* out_info, void* user_data);
// 查询页签列表，返回非 0 表示成功
// Query the tab list; return non-zero on success
typedef int  (*CrimsonModGetTabsFn)(const char* lang_code, CrimsonModTabList* out_tabs, void* user_data);
// 查询指定页签的内容，返回非 0 表示成功
// Query the given tab's content; return non-zero on success
typedef int  (*CrimsonModGetTabContentFn)(const char* tab_key, const char* lang_code, CrimsonModTabContent* out_content, void* user_data);
// 查询模组主页信息，返回非 0 表示成功
// Query the mod homepage info; return non-zero on success
typedef int  (*CrimsonModGetHomepageFn)(const char* lang_code, CrimsonModHomepage* out_homepage, void* user_data);

// 单项配置被修改时通知模组
// Notify the mod when a single setting changes
typedef void (*CrimsonModOnSettingChangedFn)(const char* tab_key, const char* item_key, const CrimsonSettingValue* new_value, void* user_data);
// 设置项被激活（如按下确认键）时通知模组
// Notify the mod when a setting item is activated (e.g. confirm key pressed)
typedef void (*CrimsonModOnItemActivatedFn)(const char* tab_key, const char* item_key, void* user_data);
// 按钮被点击时通知模组
// Notify the mod when a button is clicked
typedef void (*CrimsonModOnButtonClickedFn)(const char* tab_key, const char* item_key, void* user_data);
// 恢复默认设置时通知模组
// Notify the mod when defaults are restored
typedef void (*CrimsonModResetDefaultsFn)(const char* tab_key, void* user_data);
// 保存快照仅含已加载、非模组托管页签中的可保存条目；在回调内复制并合并到模组完整配置。
// Save snapshots contain eligible values from loaded, host-managed tabs; copy and merge them into the complete mod configuration.
typedef void (*CrimsonModSaveConfigFn)(const CrimsonModConfigEntry* entries, uint32_t entry_count, void* user_data);

// 自绘配置行生命周期回调
// Custom-drawn row lifecycle callbacks
// 自绘行获得焦点进入时调用
// Called when the custom row gains focus and is entered
typedef void (*CrimsonModCustomRowEnterFn)(const char* tab_key, const char* item_key, void* user_data);
// 自绘行失去焦点退出时调用
// Called when the custom row loses focus and is exited
typedef void (*CrimsonModCustomRowExitFn)(const char* tab_key, const char* item_key, void* user_data);
// 自绘行每帧渲染
// Per-frame render of the custom row
typedef void (*CrimsonModCustomRowRenderFn)(const char* tab_key, const char* item_key, const CrimsonCustomRenderContext* ctx, void* user_data);
// 自绘行输入分发，返回非 0 表示事件已被消费
// Custom row input dispatch; return non-zero if the event was consumed
// 交互行优先处理上下左右、确认、返回与重置；返回 0 交给宿主。菜单开关和页签切换始终由宿主管理。
// Interactive rows handle directions, activate, back and reset first; zero defers to the host. Menu toggle and tab switching remain host-owned.
typedef int  (*CrimsonModCustomRowInputFn)(const char* tab_key, const char* item_key, const CrimsonCustomInputEvent* ev, void* user_data);

// 独立注册按钮与激活事件的回调函数签名
// Callback signatures for independently registered button and activation events
// 按钮触发回调（由 set_item_callbacks 注册）
// Button click callback (registered via set_item_callbacks)
typedef void (*CrimsonModButtonCallbackFn)(const char* mod_id, const char* item_key, void* user_data);
// 设置项激活回调（由 set_item_callbacks 注册）
// Item activation callback (registered via set_item_callbacks)
typedef void (*CrimsonModItemActivatedFn)(const char* mod_id, const char* tab_key, const char* item_key, void* user_data);

// 模组注册描述（调用 register_mod 传入，不预先加载所有设置项）
// Mod registration descriptor (passed to register_mod; setting items are not all preloaded)
typedef struct CrimsonModRegistration {
    uint32_t    abi_version;                // 必须等于 CRIMSON_MOD_SETTINGS_ABI_VERSION (1)
                                            // Must equal CRIMSON_MOD_SETTINGS_ABI_VERSION (1)
    // 注册结构大小；调用方必须填写 sizeof(CrimsonModRegistration)。
    // Registration size; callers must set sizeof(CrimsonModRegistration).
    uint32_t    struct_size;
    const char* mod_id;                     // 唯一模组 ID
                                            // Unique mod ID
    const char* fallback_name;              // 兜底名称（当 get_mod_info 未提供时使用）
                                            // Fallback name (used when get_mod_info is not provided)
    const char* mod_version;                // 版本号
                                            // Version string
    const char* mod_author;                 // 作者
                                            // Author
    uint8_t     has_homepage;               // 1 表示提供可选模组主页
                                            // 1 = an optional mod homepage is provided
    // 保留字节，用于结构体对齐
    // Reserved bytes for struct alignment
    uint8_t     reserved[3];
    void*       user_data;                  // 透传给所有回调的用户指针
                                            // User pointer passed through to all callbacks

    // 查询模组基础信息的回调
    // Callback to query mod basic info
    CrimsonModGetInfoFn          get_mod_info;
    // 查询页签列表的回调
    // Callback to query the tab list
    CrimsonModGetTabsFn          get_tabs;
    // 查询页签内容的回调
    // Callback to query tab content
    CrimsonModGetTabContentFn    get_tab_content;
    CrimsonModGetHomepageFn      get_homepage;       // 可独立提供外部链接；has_homepage 控制页签显示
                                                      // May provide an external link independently; has_homepage controls the tab
    CrimsonModOnSettingChangedFn on_setting_changed; // 可选：单项配置 x 被修改时通知
                                                      // Optional: notified when a single setting changes
    CrimsonModOnItemActivatedFn  on_item_activated;  // 配置项激活事件
                                                      // Item activation event
    CrimsonModOnButtonClickedFn  on_button_clicked;  // 按钮触发回调
                                                      // Button click callback
    // 恢复默认的回调
    // Reset-to-defaults callback
    CrimsonModResetDefaultsFn    reset_defaults;
    CrimsonModSaveConfigFn       on_save_config;     // 已加载普通页签的保存快照；模组负责合并完整配置
                                                      // Save snapshot of loaded ordinary tabs; the mod merges its complete configuration
    // 自绘行进入回调
    // Custom row enter callback
    CrimsonModCustomRowEnterFn   on_custom_row_enter;
    // 自绘行退出回调
    // Custom row exit callback
    CrimsonModCustomRowExitFn    on_custom_row_exit;
    // 自绘行渲染回调
    // Custom row render callback
    CrimsonModCustomRowRenderFn  on_custom_row_render;
    // 自绘行输入回调
    // Custom row input callback
    CrimsonModCustomRowInputFn   on_custom_row_input;
} CrimsonModRegistration;

// 文本编辑器句柄与外观。使用默认初始化函数后可覆盖颜色、字号、字体族及内边距；空字体族跟随游戏当前语言。
// Text editor handles and appearance. Initialize defaults then override colors, font size/family and padding; an empty family follows the current game language.
typedef uint64_t CrimsonTextEditorHandle;
typedef struct CrimsonTextEditorStyle {
    const wchar_t* font_family;
    float font_size;
    float padding;
    float border_width;
    CrimsonColorRGBA text_color;
    CrimsonColorRGBA background_color;
    CrimsonColorRGBA border_color;
    CrimsonColorRGBA selection_color;
    CrimsonColorRGBA caret_color;
} CrimsonTextEditorStyle;

typedef enum CrimsonTextEditorResult {
    CRIMSON_EDITOR_CHANGED = 1,
    CRIMSON_EDITOR_COMMITTED = 2,
    CRIMSON_EDITOR_CANCELLED = 4,
    CRIMSON_EDITOR_FOCUSED = 8
} CrimsonTextEditorResult;

// 刷新只标记缓存失效；回调在下次需要对应内容时执行。
// Refresh invalidates caches; callbacks run when that content is next needed.
typedef enum CrimsonRefreshScope {
    CRIMSON_REFRESH_MOD_LIST = 0,
    CRIMSON_REFRESH_MOD = 1,
    CRIMSON_REFRESH_TABS = 2,
    CRIMSON_REFRESH_TAB = 3
} CrimsonRefreshScope;

// 一次替换条目的两个独立回调；保留各自用户指针，空结构指针移除两者。
// Replace both independent item callbacks together, retaining separate user pointers; a null descriptor removes both.
typedef struct CrimsonItemCallbacks {
    CrimsonModButtonCallbackFn on_button;
    void* button_user_data;
    CrimsonModItemActivatedFn on_activated;
    void* activated_user_data;
} CrimsonItemCallbacks;

// 叠加层字段掩码；部分更新只修改选中字段，新建时必须包含 CONTENT。
// Overlay field mask; patches change only selected fields, and creation requires CONTENT.
typedef enum CrimsonOverlayFields {
    CRIMSON_OVERLAY_CONTENT = 1,
    CRIMSON_OVERLAY_ORDER = 2,
    CRIMSON_OVERLAY_ENABLED = 4,
    // 图层需要宿主提供游戏画面：只有 Present 后端可得，DirectComposition 会拒绝该图层。
    // The layer needs the host game frame: only the Present backend can supply it and DirectComposition refuses
    // the layer. The bit rides in the existing mask, so no struct member grows.
    CRIMSON_OVERLAY_GAME_FRAME = 8,
    // 任一启用图层请求此偏好时，兼容的 D3D12 Present 会在插帧前一起绘制菜单和所有图层。
    // On compatible D3D12 Present sessions, any enabled request moves the menu and all layers before frame generation.
    // 无请求、不支持或提交前失败时，整帧使用常规路径。已提交的绘制不会重复执行。
    // Without a request or on incompatibility or failure before dispatch, the whole frame uses the normal path.
    CRIMSON_OVERLAY_PRE_FG = 16,
    // 常规更新集合。游戏帧访问与帧生成前绘制偏好仍须独立声明。
    // Ordinary update fields. Game-frame access and pre-frame-generation preference remain expressly opt-in.
    CRIMSON_OVERLAY_ALL = 7
} CrimsonOverlayFields;

typedef struct CrimsonOverlayLayer {
    uint32_t fields;
    const char* display_name;
    CrimsonModOverlayRenderFn on_render;
    void* user_data;
    int32_t z_order;
    int enabled;
} CrimsonOverlayLayer;

// 文件访问模式位：可组合，写入与追加自动获得写权限
// File access mode bits: combinable, write and append imply write access
typedef enum CrimsonFileMode {
    CRIMSON_FILE_READ = 1,
    CRIMSON_FILE_WRITE = 2,
    CRIMSON_FILE_APPEND = 4,
    CRIMSON_FILE_CREATE = 8,
    CRIMSON_FILE_TRUNCATE = 16
} CrimsonFileMode;

// 流式文件句柄，0 表示无效；支持分块读写，绝不要求整文件进入内存
// Streaming file handle where 0 is invalid; reads and writes are chunked and never require the whole file in memory
typedef void* CrimsonFileHandle;

// 弹窗独立于菜单；字符串在提交时复制，结果回调在渲染线程执行一次。
// Dialogs are independent of the menu; strings are copied on submission and results run once on the render thread.
typedef uint64_t CrimsonDialogHandle;
typedef enum CrimsonDialogResult {
    CRIMSON_DIALOG_YES = 1,
    CRIMSON_DIALOG_NO = 2,
    CRIMSON_DIALOG_CANCELLED = 3
} CrimsonDialogResult;
typedef void (*CrimsonDialogResultFn)(CrimsonDialogHandle dialog, CrimsonDialogResult result, void* user_data);
typedef struct CrimsonDialogOptions {
    const char* title;
    const char* message;
    const char* yes_text;
    const char* no_text;
    // 两个按钮各自的长按毫秒数；0 为单击，支持键鼠与手柄，Esc/B 同样遵守否按钮时长。
    // Independent button hold durations in milliseconds; 0 means click, with keyboard/mouse/gamepad support; Esc/B respects the No duration.
    uint32_t yes_hold_ms;
    uint32_t no_hold_ms;
    CrimsonDialogResultFn on_result;
    void* user_data;
} CrimsonDialogOptions;

// 输入弹窗在提交时复制 UTF-8 文本；回调在渲染线程执行，text 只在回调期间有效。
// Input dialogs copy UTF-8 text on submission; callbacks run on the render thread and text is valid only during the callback.
// YES 返回确认文本；NO 与 CANCELLED 返回空指针。卸载前注销模组，禁止在回调中卸载。
// YES returns accepted text; NO and CANCELLED return null. Unregister before unloading and never unload inside a callback.
// 在回调外注销会等待已开始的弹窗结果回调；回调不得等待正在注销的工作线程。
// Unregister outside callbacks waits for active dialog results; callbacks must not wait for a worker that is unregistering.
typedef void (*CrimsonInputDialogResultFn)(CrimsonDialogHandle dialog, CrimsonDialogResult result, const char* text, void* user_data);
typedef struct CrimsonInputDialogOptions {
    uint32_t struct_size;
    const char* title;
    const char* initial_text;
    // UTF-8 字节上限，不含终止符；0 使用单行 128、多行 4096，最大 131072。
    // UTF-8 byte limit excluding the terminator; zero uses 128 for single line or 4096 for multiline, maximum 131072.
    uint32_t max_bytes;
    uint32_t reserved;
    CrimsonInputDialogResultFn on_result;
    void* user_data;
} CrimsonInputDialogOptions;

// 透明页面省略宿主全屏背景与页面底板；保留返回导航和模态输入隔离。
// Transparent pages omit the host full-screen backdrop and page sheet while retaining back navigation and modal input isolation.
typedef enum CrimsonCustomPageFlags {
    CRIMSON_PAGE_DEFAULT = 0,
    CRIMSON_PAGE_TRANSPARENT = 1,
    // 使用已注册页签的控件填充第三层，page_id 为页签键，宿主处理绘制和输入。
    // Populate the third level from a registered tab. page_id is the tab key and the host handles rendering and input.
    CRIMSON_PAGE_HOST_CONTROLS = 2,
    // 保留基础框架（版本号、装饰线与底部按键提示），去掉顶部页签栏并将默认画布上移至页签栏区域。
    // Keep the base frame (version label, deco lines, bottom keyguide) without the top tab bar and expand the canvas top into the tab bar area.
    CRIMSON_PAGE_NO_TABBAR = 1u << 2,
    // 全屏画布模式（与第三层页面一致：占满主视口安全区域，保留底部按键提示与 ESC 返回）。
    // Fullscreen canvas mode (matches third-level pages: fills the main viewport safe area while keeping bottom keyguide and Esc back).
    CRIMSON_PAGE_FULLSCREEN = 1u << 3
} CrimsonCustomPageFlags;
typedef struct CrimsonCustomPageOptions {
    uint32_t struct_size;
    uint32_t flags;
    CrimsonModCustomPageCallbacks callbacks;
    void* user_data;
} CrimsonCustomPageOptions;

// 宿主在接收回调时取得一份 user_data 引用，并在最后一个快照或排队回调结束后释放。
// The host retains one user_data reference when accepting callbacks and releases it after the last snapshot or queued callback.
// 两个函数都必须可跨线程调用，并由调用方持有初始引用直到注册调用返回。
// Both functions must be thread-safe. The caller holds its initial reference until the registration call returns.
typedef struct CrimsonCallbackLifetime {
    void (*retain)(void* user_data);
    void (*release)(void* user_data);
} CrimsonCallbackLifetime;

// 玩家可在模组列表中统一启停模组；宿主停止绘制其叠加层、派发其热键并隐藏其设置，模组自身负责停止游戏内效果。
// Players switch mods in the list; the host stops overlays, hotkeys and settings, while each mod stops its own gameplay effects.
enum CrimsonModEnableFlags {
    CRIMSON_MOD_ENABLE_DEFAULT = 0,
    // 模组无法在运行中启停：切换只保存选择，重启游戏后生效，期间不调用监听。
    // The mod cannot switch at runtime: toggling only stores the choice, it applies after restarting the game, and the listener is not called meanwhile.
    CRIMSON_MOD_ENABLE_REQUIRES_RESTART = 1
};

// 回调在宿主渲染线程、注册表锁外执行，受回调超时监视；enabled 为 1 表示启用，0 表示禁用。
// The callback runs on the host render thread outside registry locks under the callback watchdog; enabled is 1 for enabled and 0 for disabled.
typedef void (*CrimsonModEnabledChangedFn)(void* user_data, int enabled);
// 返回 1 表示启用，0 表示禁用，-1 表示参数无效；未注册的 ID 返回保存的选择，便于注册前决定是否安装功能。
// Returns 1 when enabled, 0 when disabled and -1 for an invalid argument; an unregistered ID reports the stored choice so a mod can decide before registering.
typedef int (*CrimsonModMenuIsModEnabledFn)(const char* mod_id);
// 模组须已注册；空回调清除监听，flags 始终设置重启策略。成功返回 1，模组不存在、标志未知或 ID 无效返回 0。
// The mod must be registered; a null callback clears the listener and flags always set the restart policy. Returns 1 on success, otherwise 0.
typedef int (*CrimsonModMenuSetEnabledListenerFn)(const char* mod_id, CrimsonModEnabledChangedFn on_changed,
                                                  void* user_data, uint32_t flags);
// 旧二进制兼容入口只转发统一函数表；新接入始终通过 CrimsonModMenu_GetApi。
// Legacy binary entry points only forward to the unified table; new integrations always use CrimsonModMenu_GetApi.
CRIMSON_HOST_API int CrimsonModMenu_IsModEnabled(const char* mod_id);
CRIMSON_HOST_API int CrimsonModMenu_SetEnabledListener(const char* mod_id, CrimsonModEnabledChangedFn on_changed,
                                                       void* user_data, uint32_t flags);
// 放弃通知包含全部普通页签键（包括未加载页签），借用数据仅在回调内有效；模组从已保存状态恢复这些页签。
// Discard receives all ordinary tab keys, including unloaded tabs, borrowed for the callback; restore these tabs from saved state.
// 渲染线程调用，返回 1 表示恢复成功；0、异常或超时保留待保存状态。不要读写文件或等待注销线程。
// Runs on the render thread; return 1 on restoration, while zero, exceptions or timeout retain pending edits. Avoid file I/O and waiting for unregister.
typedef int (*CrimsonModDiscardChangesFn)(const char* const* tab_keys, uint32_t tab_count, void* user_data);
// 空回调移除监听；替换、移除和注销等待当前放弃回调，回调外返回后可释放旧用户状态。
// A null callback removes the listener; replacement, removal and unregister wait for active discards, allowing old state release after returning outside callbacks.
typedef int (*CrimsonModMenuSetDiscardCallbackFn)(const char* mod_id, CrimsonModDiscardChangesFn callback, void* user_data);

// 知识弹窗图片使用顶行优先、非预乘 RGBA8；宿主在返回前复制像素，因此像素缓冲区可立即释放。
// Knowledge popup images use top-down straight RGBA8; the host copies pixels before returning, so the buffer can be released immediately.
// 宽高各为 1..512，stride_bytes 至少为 width*4，byte_count 覆盖最后一行；struct_size 必须等于 sizeof(CrimsonKnowledgePopupImage)。
// Width and height are 1..512, stride_bytes is at least width*4, byte_count covers the last row, and struct_size must equal sizeof(CrimsonKnowledgePopupImage).
typedef struct CrimsonKnowledgePopupImage {
    uint32_t struct_size;
    uint32_t width;
    uint32_t height;
    uint32_t stride_bytes;
    const uint8_t* pixels_rgba8;
    uint64_t byte_count;
} CrimsonKnowledgePopupImage;

#define CRIMSON_KNOWLEDGE_IMAGE_MAX_EDGE 512u

// 知识弹窗沿用游戏原生知识信息面板：可选大图、分类小标题、黄色标题与米色正文，只有一个关闭按键组。
// Knowledge popups reuse the native knowledge information panel: optional large image, category caption, yellow title and beige body, with one dismissal keyguide.
// 标题与正文必须非空，其余字符串可为空；struct_size 必须等于 sizeof(CrimsonKnowledgePopup)。
// Title and message must be populated and other strings may be empty; struct_size must equal sizeof(CrimsonKnowledgePopup).
// 用户关闭报告 CRIMSON_DIALOG_NO，close_dialog 取消报告 CRIMSON_DIALOG_CANCELLED。
// User dismissal reports CRIMSON_DIALOG_NO and a close_dialog cancellation reports CRIMSON_DIALOG_CANCELLED.
typedef struct CrimsonKnowledgePopup {
    uint32_t struct_size;
    const char* category;
    const char* title;
    const char* message;
    const char* close_text;
    const CrimsonKnowledgePopupImage* image;
    CrimsonDialogResultFn on_result;
    void* user_data;
} CrimsonKnowledgePopup;

// 与 show_dialog 共用弹窗队列、容量、所有权与结果回调线程；图片像素保留到弹窗关闭。
// Shares the dialog queue, capacity, ownership and result thread with show_dialog; image pixels stay owned until the popup closes.
typedef CrimsonDialogHandle (*CrimsonModMenuShowKnowledgePopupFn)(const char* mod_id, const CrimsonKnowledgePopup* popup);

// 页签操作复制字符串，最多四项；按下时调用注册的 on_button_clicked。
// Tab actions copy strings, allow up to four entries, and invoke the registered on_button_clicked on press.
typedef struct CrimsonTabAction {
    const char* key;
    const char* label;
    uint32_t keyboard_vk;
    uint32_t gamepad_button;
    uint8_t enabled;
} CrimsonTabAction;

// 独立按钮可铺满行宽，说明可显示在标题下方；不改变设置值或注册 ABI。
// Standalone buttons may fill their row and show descriptions below the title without changing values or the registration ABI.
typedef enum CrimsonItemPresentation {
    CRIMSON_PRESENTATION_DEFAULT = 0,
    CRIMSON_PRESENTATION_ACTION_ROW = 1,
    CRIMSON_PRESENTATION_DESCRIPTION_BELOW = 2,
    // 显式为普通行保留图标位；无图标时留空，标题与下方说明仍按同一列排版。
    // Explicitly reserve the icon slot so titles and descriptions align even without an icon.
    CRIMSON_PRESENTATION_RESERVE_ICON_SPACE = 4
} CrimsonItemPresentation;

typedef int (*CrimsonModMenuSetTabActionsFn)(const char*, const char*, const CrimsonTabAction*, uint32_t);
// 模组按键提示：宿主用自己的按键提示条绘制，只出现在该模组自己的第三层页面底部。
// The host draws mod key hints in the footer of the mod's own third-level page.
// 模组提示按发布顺序排列，宿主的 Esc 与手柄返回提示收尾，且每种设备只显示一个返回提示。
// Mod hints appear in published order, followed by one native Back guide for the current input device.
// key 是稳定标识，label 是模组已本地化的文字，keyboard_vk 与 gamepad_button 至少提供一个。
// Use a stable key, a localized label, and at least one of keyboard_vk and gamepad_button.
// 提示仅用于展示，可以包含方向键等导航输入。
// Hints are display only and can include navigation inputs such as arrow keys.
typedef struct CrimsonKeyHint {
    const char* key;
    const char* label;
    uint32_t keyboard_vk;
    uint32_t gamepad_button;
} CrimsonKeyHint;

// 多键提示打包宏：在保留同一 ABI 结构的前提下把 2 至 4 个虚拟键码（各占 1 字节）打包进 keyboard_vk，用于“Q & E”或方向键组合提示。
// Multi-key hint packing macros: pack 2 to 4 virtual-key codes (one byte each) into keyboard_vk without changing the ABI struct, for "Q & E" or arrow-cluster hints.
#define CRIMSON_KEY_HINT_PACK_VK2(vk1, vk2) \
    ((uint32_t)(uint8_t)(vk1) | ((uint32_t)(uint8_t)(vk2) << 8))
#define CRIMSON_KEY_HINT_PACK_VK3(vk1, vk2, vk3) \
    ((uint32_t)(uint8_t)(vk1) | ((uint32_t)(uint8_t)(vk2) << 8) | ((uint32_t)(uint8_t)(vk3) << 16))
#define CRIMSON_KEY_HINT_PACK_VK4(vk1, vk2, vk3, vk4) \
    ((uint32_t)(uint8_t)(vk1) | ((uint32_t)(uint8_t)(vk2) << 8) | ((uint32_t)(uint8_t)(vk3) << 16) | ((uint32_t)(uint8_t)(vk4) << 24))
#define CRIMSON_KEY_HINT_VK_ARROWS \
    CRIMSON_KEY_HINT_PACK_VK4(0x26u, 0x28u, 0x25u, 0x27u)

// 最多八项（页签操作是每页四项，这里每个模组只有一份，所以翻倍），label 不超过 256 字节；
// key 必须唯一，重复的标识或按键会被拒绝。提示条放不下时宿主自动换行，与宿主自己的提示一致。
// At most eight entries (tab actions cap at four per tab; this is one list per mod, so the cap doubles) with
// labels of at most 256 bytes; keys must be unique and a repeated id or binding is rejected. The bar wraps
// onto another row when it runs out of width, exactly as the host's own hints do.
#define CRIMSON_KEY_HINT_MAX_COUNT 8u
#define CRIMSON_KEY_HINT_MAX_LABEL_BYTES 256u

// count 为零或 hints 为空指针时清除该模组的全部提示；模组注销或被禁用时宿主一并清除。
// A zero count or a null hints pointer clears every hint of the mod; unregistering or disabling the mod clears them too.
typedef int (*CrimsonModMenuSetKeyHintsFn)(const char*, const CrimsonKeyHint*, uint32_t);

typedef int (*CrimsonModMenuSetItemPresentationFn)(const char*, const char*, const char*, uint32_t);
// 普通设置行的图标使用从上到下、非预乘的 RGBA8；宿主在返回前复制像素，传空指针清除。
// Ordinary setting-row icons use top-down straight RGBA8; the host copies pixels before returning, and a null descriptor clears the icon.
// 宽高各为 1..256，stride_bytes 至少为 width*4，byte_count 覆盖最后一行；struct_size 必须等于 sizeof(CrimsonItemIcon)。
// Width and height are 1..256, stride_bytes is at least width*4, byte_count covers the last row, and struct_size must equal sizeof(CrimsonItemIcon).
typedef struct CrimsonItemIcon {
    uint32_t struct_size;
    uint32_t width;
    uint32_t height;
    uint32_t stride_bytes;
    const uint8_t* pixels_rgba8;
    uint64_t byte_count;
} CrimsonItemIcon;
typedef int (*CrimsonModMenuSetItemIconFn)(const char*, const char*, const char*, const CrimsonItemIcon*);
// 控件行使用菜单已有的功能图标；None 清除图标。
// Use an existing menu function icon on the row. None clears the icon.
typedef enum CrimsonFunctionIcon {
    CRIMSON_FUNCTION_ICON_NONE = 0,
    CRIMSON_FUNCTION_ICON_BACK,
    CRIMSON_FUNCTION_ICON_FORWARD,
    CRIMSON_FUNCTION_ICON_CONFIRM,
    CRIMSON_FUNCTION_ICON_CANCEL,
    CRIMSON_FUNCTION_ICON_FILE,
    CRIMSON_FUNCTION_ICON_KEYBOARD,
    CRIMSON_FUNCTION_ICON_CLEAR
} CrimsonFunctionIcon;
// 设置行悬停提示为不超过 CRIMSON_ITEM_TOOLTIP_MAX_BYTES 字节的 UTF-8 文本；宿主在返回前复制，空指针或空串清除。
// Setting-row tooltips are UTF-8 text of at most CRIMSON_ITEM_TOOLTIP_MAX_BYTES bytes; the host copies it before returning, and null or empty clears it.
// 每个模组最多保留 CRIMSON_ITEM_TOOLTIP_MAX_COUNT 个提示；提示在内容刷新和语言切换后保留，需由模组按新语言重新设置。
// Each mod retains at most CRIMSON_ITEM_TOOLTIP_MAX_COUNT tooltips; they survive content refreshes and language changes, so the mod republishes them per language.
#define CRIMSON_ITEM_TOOLTIP_MAX_BYTES 1024u
#define CRIMSON_ITEM_TOOLTIP_MAX_COUNT 4096u
typedef int (*CrimsonModMenuSetItemTooltipFn)(const char*, const char*, const char*, const char*);
// 自主管理页签由模组负责保存和确认，宿主不把这些值加入未保存状态或配置快照。
// Managed tabs own saving and confirmation; the host excludes their values from dirty state and config snapshots.
typedef int (*CrimsonModMenuSetTabManagedFn)(const char*, const char*, int);
// 轮盘标志：HIDE 仅在菜单显示，ONLY 仅在轮盘显示，PIN 优先排列；0 恢复菜单与轮盘默认显示。
// Radial flags: HIDE shows an item only in the menu, ONLY only in the wheel, PIN sorts it first; 0 restores menu and wheel defaults.
// HIDE 与 ONLY 互斥；不支持轮盘的控件保留菜单入口；这些标志由模组作者管理。
// HIDE and ONLY are mutually exclusive; unsupported controls keep their menu entry; mod authors manage these flags.
// 宿主在返回前复制键名；可在条目加载前设置并跨内容刷新保留；失败返回 0，成功返回 1。
// The host copies keys before returning; flags can precede loading and survive refreshes; returns 0 on failure and 1 on success.
typedef enum CrimsonItemRadialFlags {
    CRIMSON_RADIAL_DEFAULT = 0,
    CRIMSON_RADIAL_HIDE = 1,
    CRIMSON_RADIAL_PIN = 2,
    CRIMSON_RADIAL_ONLY = 4
} CrimsonItemRadialFlags;
typedef int (*CrimsonModMenuSetItemRadialFn)(const char*, const char*, const char*, uint32_t);

// 轮盘状态展示模式：NONE 按控件原生类型展示；TOGGLE 转为开/关状态；MULTI 转为多状态列表。
// Radial state presentation mode: NONE uses native control display; TOGGLE presents ON/OFF; MULTI presents a multi-state list.
typedef enum CrimsonRadialStateMode {
    CRIMSON_RADIAL_STATE_NONE = 0,
    CRIMSON_RADIAL_STATE_TOGGLE = 1,
    CRIMSON_RADIAL_STATE_MULTI = 2
} CrimsonRadialStateMode;

// 轮盘条目配置（支持将按钮或热键绑定控件转换为轮盘开关或多状态控件；传 nullptr 重置）。
// Radial item options (allows button or hotkey-bind controls to present as toggle or multi-state switches on the wheel; pass nullptr to reset).
typedef struct CrimsonRadialItemOptions {
    uint32_t struct_size;
    // CrimsonItemRadialFlags 组合（HIDE 与 ONLY 互斥）。
    // Combination of CrimsonItemRadialFlags (HIDE and ONLY are mutually exclusive).
    uint32_t flags;
    // CrimsonRadialStateMode 枚举值。
    // CrimsonRadialStateMode enum value.
    uint32_t state_mode;
    uint32_t reserved;
    // 多状态标签数组（MULTI 模式必填；TOGGLE 模式可选，最多 2 项依次覆盖关/开文案）。
    // State label array (required for MULTI; optional for TOGGLE, up to 2 entries overriding off/on labels).
    const char* const* states;
    // 状态数量（MULTI 模式至少 1；TOGGLE 模式为 0 或 2）。
    // Number of states (at least 1 for MULTI; 0 or 2 for TOGGLE).
    uint32_t state_count;
    // 初始激活状态索引（MULTI 模式 0..state_count-1；TOGGLE 模式 0=关, 非0=开）。
    // Initial active state index (0..state_count-1 for MULTI; 0=off, non-zero=on for TOGGLE).
    int32_t active_state;
    // 可选扇区高亮覆盖：-1 自动（TOGGLE 看 active_state!=0，MULTI 看 active_state>0），0 灭，1 亮。
    // Optional sector highlight override: -1 auto (TOGGLE active_state!=0, MULTI active_state>0), 0 off, 1 on.
    int32_t is_active;
    uint32_t reserved2;
} CrimsonRadialItemOptions;

// 轮盘条目运行时状态更新（可随时由模组推送，线程安全且不重建页签）。
// Runtime radial item state update (mods can push this from any thread without rebuilding tabs).
typedef struct CrimsonRadialItemState {
    uint32_t struct_size;
    // 当前状态索引（TOGGLE 模式 0=关, 非0=开；MULTI 模式 0..state_count-1）。
    // Current state index (0=off, non-zero=on for TOGGLE; 0..state_count-1 for MULTI).
    int32_t active_state;
    // 可选扇区高亮覆盖：-1 自动，0 灭，1 亮。
    // Optional sector highlight override: -1 auto, 0 off, 1 on.
    int32_t is_active;
    uint32_t reserved;
    // 可选单次状态文案覆盖（nullptr 保留状态表或默认 ON/OFF 文案）。
    // Optional status label override (nullptr keeps the state table or default ON/OFF label).
    const char* status_text;
} CrimsonRadialItemState;

typedef int (*CrimsonModMenuSetItemRadialOptionsFn)(const char* mod_id, const char* tab_key,
    const char* item_key, const CrimsonRadialItemOptions* options);
typedef int (*CrimsonModMenuSetItemRadialStateFn)(const char* mod_id, const char* tab_key,
    const char* item_key, const CrimsonRadialItemState* state);

// 数据单元格使用从零开始的行列号；颜色透明度为零时保留主题正文颜色。
// Data cells use zero-based row and column indices; zero alpha retains the theme text color.
typedef struct CrimsonTableCellStyle {
    uint32_t row;
    uint32_t column;
    CrimsonColorRGBA text_color;
} CrimsonTableCellStyle;

// 按稳定标识复制整份样式，可在页签加载前设置；零数量清空样式，刷新后保留，注销时释放。
// Copy the complete style list by stable IDs, even before loading a tab; zero count clears it, refresh retains it, unregister releases it.
// 每个坐标必须在公开表格上限内；当前表格之外的坐标忽略，重复坐标取最后一项。
// Coordinates must fit the public table limits; positions outside the current table are ignored and the last duplicate wins.
typedef int (*CrimsonModMenuSetTableCellStylesFn)(const char* mod_id, const char* tab_key,
    const char* item_key, const CrimsonTableCellStyle* styles, uint32_t count);

// 只复制已经加载的游戏字体，不执行资源读取。
// Copy loaded game fonts without performing resource reads.
// family_capacity 使用 wchar_t 数量；collection 为保留槽位，恒收到空指针，调用方无需释放。
// family_capacity counts wchar_t elements; collection is a reserved slot that always receives null, so there is
// nothing for the caller to release.
// 返回 0 表示字体尚未就绪，可以重试；字体族名以复制形式返回，宿主的字体选择策略保持不变。
// Zero means the fonts are not ready yet and the call can be retried; the family name is copied out and the host
// font policy is unchanged.
typedef int (*CrimsonModMenuCopyGameFontFn)(wchar_t* family, uint32_t family_capacity, void** collection);
// 字体加载或语言变化后递增；调用方可在版本改变时重新复制字体。
// Increments after loading or language changes; callers can copy the font when the revision changes.
typedef uint64_t (*CrimsonModMenuGameFontRevisionFn)(void);


// 复制当前已解析语言代码到调用方缓冲区；容量包括结尾零字节，成功返回 1。
// Copy the resolved active language into caller storage; capacity includes the null terminator, success returns 1.
// 缓冲区无效、容量不足或语言未就绪时返回 0；在工作线程调用，不改变注册 ABI。
// Return 0 for invalid storage, insufficient capacity or an unavailable language; call on a worker, preserving the registration ABI.
typedef int (*CrimsonModMenuCopyActiveLanguageFn)(char* code, uint32_t capacity);

// 后台线程查询图层状态：0 未注册，1 已禁用，2 已启用；不改变注册 ABI。
// Query layer state on a worker: 0 absent, 1 disabled, 2 enabled; preserves the registration ABI.
typedef int (*CrimsonModMenuOverlayStateFn)(const char* mod_id, const char* layer_id);

// 宿主托管保存：宿主把模组的持久设置写入 ASI 旁的 CrimsonModMenu.mods\<mod_id>.ini，并在加载页签时套用。
// Host-managed saving: the host writes a mod's persistent settings to CrimsonModMenu.mods\<mod_id>.ini next to the ASI and applies them when tabs load.
// 两项操作都可在任意线程、注册模组之前调用；宿主在返回前复制全部输入字符串。
// Both operations may be called from any thread, also before the mod registers; the host copies every input string before returning.

// 目前没有可选标志；未知标志会被拒绝，便于以后扩展。
// No optional flags exist yet; unknown flags are rejected so future flags remain detectable.
#define CRIMSON_HOST_PERSISTENCE_DEFAULT 0u

// GetStoredValue 的返回值。
// Return values of GetStoredValue.
#define CRIMSON_STORED_VALUE_FOUND 1
#define CRIMSON_STORED_VALUE_MISSING 0
#define CRIMSON_STORED_VALUE_BUFFER_TOO_SMALL (-1)


// 启用后保存会把快照合并进宿主文件，再调用模组的 on_save_config（可为空）；成功返回 1，非法 ID 或未知标志返回 0。
// Once enabled, saving merges the snapshot into the host file, then calls the mod's on_save_config (which may be null); returns 1 on success, 0 for an invalid ID or unknown flags.
typedef int (*CrimsonModMenuEnableHostPersistenceFn)(const char* mod_id, uint32_t flags);
// 读取已存储的值，不校验控件约束；字符串复制到 text_buffer，out_value->str_val 指向该缓冲区。
// Read a stored value without checking control constraints; strings are copied into text_buffer and out_value->str_val points at it.
// out_text_bytes 可为空，字符串时写入所需字节数（含结尾零），缓冲区不足时返回 -1 且不写入文本。
// out_text_bytes may be null; for strings it receives the required bytes including the terminator, and a short buffer returns -1 without writing text.
typedef int (*CrimsonModMenuGetStoredValueFn)(const char* mod_id, const char* tab_key, const char* item_key,
    CrimsonSettingValue* out_value, char* text_buffer, uint32_t text_capacity, uint32_t* out_text_bytes);

// 图表附加在已注册的 LONG_TEXT 行上；旧宿主没有这些表成员时仍显示该行的标题与说明文本。
// Charts attach to a registered LONG_TEXT row; an older host without these table members still shows that row's title and description text.
#define CRIMSON_CHART_MAX_SERIES 4u
#define CRIMSON_CHART_MAX_POINTS 512u
#define CRIMSON_CHART_DEFAULT_POINTS 120u
#define CRIMSON_CHART_MAX_HEIGHT_ROWS 8u
#define CRIMSON_CHART_DEFAULT_HEIGHT_ROWS 3u
// 每个模组最多保留的图表数量，限制最坏内存占用。
// Maximum charts retained per mod, bounding worst-case memory.
#define CRIMSON_CHART_MAX_PER_MOD 256u

enum CrimsonChartKind {
    CRIMSON_CHART_LINE = 0,
    CRIMSON_CHART_AREA = 1,
    CRIMSON_CHART_BARS = 2
};

// 未设置的边界按可见数据自动缩放；可单独固定最小值或最大值。
// Unset bounds auto-scale to the visible data; the minimum and maximum can be fixed independently.
enum CrimsonChartFlags {
    CRIMSON_CHART_FIXED_Y_MIN = 1,
    CRIMSON_CHART_FIXED_Y_MAX = 2,
    // 每条序列独占一列并独立缩放，默认仍共享绘图区。
    // Give each series its own column and scale. Shared plots remain the default.
    CRIMSON_CHART_SPLIT_SERIES = 4
};

// 一条数据序列；values 从旧到新排列，宿主复制最后 capacity 个值。color.a 为零时使用主题调色板。
// One data series; values run oldest to newest and the host copies the last capacity values. Zero color.a selects the theme palette.
typedef struct CrimsonChartSeries {
    const char* label;
    const float* values;
    uint32_t value_count;
    // 环形缓冲容量 1..512；零表示 CRIMSON_CHART_DEFAULT_POINTS 与 value_count 中的较大者（不超过 512）。
    // Ring buffer capacity 1..512; zero means the larger of CRIMSON_CHART_DEFAULT_POINTS and value_count (at most 512).
    uint32_t capacity;
    CrimsonColorRGBA color;
    uint32_t reserved;
} CrimsonChartSeries;

// struct_size 必须等于 sizeof(CrimsonChart)；value_format 为空或含一个 %f/%g 转换（如 "%.1f ms"）。
// struct_size must equal sizeof(CrimsonChart); value_format is empty or holds one %f/%g conversion (such as "%.1f ms").
typedef struct CrimsonChart {
    uint32_t struct_size;
    uint32_t kind;
    uint32_t flags;
    // 图表高度按标准行数计 1..8；零表示 3 行。
    // Chart height in standard rows 1..8; zero means 3 rows.
    uint32_t height_rows;
    float y_min;
    float y_max;
    const char* value_format;
    const CrimsonChartSeries* series;
    uint32_t series_count;
    uint32_t reserved;
} CrimsonChart;

// 宿主在返回前复制全部输入；传空指针移除图表。非有限采样值作为缺口保存并在绘制和缩放时跳过。
// The host copies all input before returning; a null chart removes it. Non-finite samples are stored as gaps and skipped when drawing and scaling.
typedef int (*CrimsonModMenuSetItemChartFn)(const char* mod_id, const char* tab_key, const char* item_key, const CrimsonChart* chart);
// 向已设置的图表序列追加一个采样，写满后覆盖最旧值；不触发页面重建，可从任意线程高频调用。
// Append one sample to a configured chart series, overwriting the oldest once full; it triggers no page rebuild and may be called frequently from any thread.
typedef int (*CrimsonModMenuPushChartSampleFn)(const char* mod_id, const char* tab_key, const char* item_key, uint32_t series_index, float value);

// Toast 是不捕获输入的主动通知，菜单关闭时也可显示；不改变注册 ABI。
// Toasts are explicit notifications without input capture, also visible with the menu closed; registration ABI stays unchanged.
typedef uint64_t CrimsonToastHandle;
typedef enum CrimsonToastStyle {
    CRIMSON_TOAST_SHORT = 0,
    CRIMSON_TOAST_PANEL = 1,
    CRIMSON_TOAST_EVENT = 2
} CrimsonToastStyle;

#define CRIMSON_TOAST_MAX_TEXT_BYTES 1024u
#define CRIMSON_TOAST_MAX_TITLE_BYTES 256u
#define CRIMSON_TOAST_MAX_SUBTITLE_BYTES 256u
// 以下两个容量常量是旧版队列模式的遗留定义，覆盖模式下不强制执行，仅为源码兼容保留。
// The two capacity constants below are legacy queue-mode definitions, not enforced in overwrite mode; they remain for source compatibility.
#define CRIMSON_TOAST_MAX_PER_MOD 8u
#define CRIMSON_TOAST_MAX_TOTAL 32u

// 旧版结构大小为 40 字节；调用方保留该值时副标题按无副标题处理。
// The previous structure size is 40 bytes; when a caller keeps that value the subtitle is treated as absent.
#define CRIMSON_TOAST_BYTES_V1 40u

// struct_size 必须精确匹配，reserved 必须为零；UTF-8 文本在返回前复制。
// struct_size must match exactly and reserved must be zero; UTF-8 strings are copied before returning.
// duration_ms 是完整显示阶段，范围 1..60000；出入场各 0..60000，零表示立即完成该阶段。
// duration_ms is the fully displayed phase, from 1..60000; each transition is 0..60000, with zero completing that phase immediately.
// SHORT 只使用单行 message，title 与 subtitle 必须为空；PANEL 与 EVENT 支持可选标题、副标题与多行正文。
// SHORT uses a single-line message and requires empty title and subtitle; PANEL and EVENT support an optional title, subtitle and multiline body.
// subtitle 只在 PANEL 与 EVENT 生效；Toast 不带图标，标题颜色沿用游戏原生色。
// subtitle applies to PANEL and EVENT only; Toasts carry no icon and keep the native title color.
typedef struct CrimsonToast {
    uint32_t struct_size;
    uint32_t style;
    const char* title;
    const char* message;
    uint32_t duration_ms;
    uint32_t fade_in_ms;
    uint32_t fade_out_ms;
    uint32_t reserved;
    // 可选副标题：struct_size 为 CRIMSON_TOAST_BYTES_V1 时按无副标题处理。
    // Optional subtitle: treated as absent when struct_size is CRIMSON_TOAST_BYTES_V1.
    const char* subtitle;
} CrimsonToast;

// 默认停留 3 秒，入场和退场各 0.5 秒；这些时长是扩展接口默认值。
// Default hold is 3 seconds, with 0.5 seconds for each transition; these durations are extension defaults.
static inline CrimsonToast CrimsonToastDefaults(void) {
    CrimsonToast value = {sizeof(CrimsonToast), CRIMSON_TOAST_SHORT, 0, 0, 3000, 500, 500, 0, 0};
    return value;
}

// 任意普通线程可调用，禁止在 DllMain 内调用。参数错误、通知被配置禁用、模组未注册或句柄耗尽时返回零，成功返回非零句柄。
// Callable from ordinary threads, never from DllMain. Invalid arguments, notifications disabled in configuration, an unregistered mod or handle exhaustion return zero; success returns a nonzero handle.
// 覆盖模式：新通知立即取消并替换当前显示或待显示的任意通知（全局仅保留最新一条），被替换通知的句柄随即失效；计时从首次绘制开始，注销或重新注册模组会立即清理其全部 Toast。
// Overwrite mode: a new notification immediately cancels and replaces any active or pending notification (only the newest is kept globally), and the replaced handle becomes invalid; timing starts at first rendering, and unregistering or re-registering a mod immediately clears its toasts.
typedef CrimsonToastHandle (*CrimsonModMenuShowToastFn)(const char* mod_id, const CrimsonToast* toast);
// 只能取消指定模组自己的句柄，立即移除；不存在、不属于该模组或已被新通知替换时返回零。
// Cancel only the named mod's own handle, removing it immediately; absent, foreign or replaced-by-a-newer-notification handles return zero.
typedef int (*CrimsonModMenuCancelToastFn)(const char* mod_id, CrimsonToastHandle handle);

// 热键类型与操作统一纳入主 API 表。
// Hotkey types and operations belong to the main API table.

#define CRIMSON_HOTKEY_KEYBOARD_INDEX UINT32_MAX
// 精确匹配手柄数字按钮；扳机只检查绑定要求，未绑定的扳机不影响触发。
// Match digital gamepad buttons exactly; triggers are required only when bound and otherwise ignored.
#define CRIMSON_HOTKEY_EXACT_GAMEPAD 1u


// 事件字符串仅在回调期间有效；手柄编号为 0 至 3，键鼠使用 KEYBOARD_INDEX。
// Event strings are borrowed for the callback only; gamepad indices are 0 through 3 and keyboard uses KEYBOARD_INDEX.
typedef struct CrimsonHotkeyEvent {
    uint32_t struct_size;
    const char* mod_id;
    const char* listener_id;
    const char* binding;
    const char* tab_key;
    const char* item_key;
    uint32_t gamepad_index;
} CrimsonHotkeyEvent;
typedef void (*CrimsonHotkeyCallbackFn)(const CrimsonHotkeyEvent* event, void* user_data);

// 独立监听复制最多 32 个绑定；Keyboard:Ctrl+F6 与 Gamepad:A 可混合，未加前缀时优先键盘。
// Standalone listeners copy up to 32 bindings; mix Keyboard:Ctrl+F6 and Gamepad:A, with keyboard preferred without a prefix.
// 设置项监听填写 tab_key 与 item_key 且清空 bindings；宿主自动加载并跟随绑定控件当前值。
// Item listeners set tab_key and item_key with no bindings; the host loads and follows the binding control's current value.
// enabled 为 0 时暂停；flags 可用 EXACT_GAMEPAD。宿主菜单、弹窗、编辑及录制期间强制暂停。
// Zero enabled pauses; flags accepts EXACT_GAMEPAD. Host menus, dialogs, editing and capture always suspend dispatch.
typedef struct CrimsonHotkeyListener {
    uint32_t struct_size;
    const char* const* bindings;
    uint32_t binding_count;
    const char* tab_key;
    const char* item_key;
    CrimsonHotkeyCallbackFn on_triggered;
    void* user_data;
    uint32_t flags;
    uint32_t enabled;
} CrimsonHotkeyListener;

// 相同 ID 原子替换，空描述移除；返回 1 表示成功，0 表示拒绝且保留原监听。
// The same ID replaces atomically and a null descriptor removes; 1 means success, 0 rejects and preserves the old listener.
// 变更与触发串行化；外部线程成功返回后旧回调已结束，自身回调内变更在该回调返回后完成清理。
// Mutations serialize with dispatch; old callbacks finish before an external caller returns, while self-mutation cleans up after that callback returns.
// 回调运行于 Present 线程；禁止在 DllMain 调用，禁止回调等待正在调用这些接口的其他线程。
// Callbacks run on the Present thread; never call from DllMain or wait inside callbacks for threads invoking these operations.


// 原生 UI 音效类型与操作统一纳入主 API 表。
// Native UI audio types and operations belong to the main API table.

typedef enum CrimsonUiSound {
    CRIMSON_SOUND_DEFAULT = 0,
    CRIMSON_SOUND_NAVIGATE = 1,
    CRIMSON_SOUND_SUB_TAB = 2,
    CRIMSON_SOUND_CONFIRM = 3,
    CRIMSON_SOUND_CANCEL = 4,
    CRIMSON_SOUND_CANCEL_ALTERNATE = 5,
    CRIMSON_SOUND_TICK = 6,
    CRIMSON_SOUND_SCROLL = 7,
    CRIMSON_SOUND_MENU_OPEN = 8,
    CRIMSON_SOUND_MENU_CLOSE = 9,
    CRIMSON_SOUND_TAB = 10,
    CRIMSON_SOUND_MODAL_OPEN = 11,
    CRIMSON_SOUND_MODAL_CLOSE = 12,
    CRIMSON_SOUND_SILENT = 13,
    CRIMSON_SOUND_COUNT = 14
} CrimsonUiSound;

// 播放返回 1 表示请求已接受，0 表示不可用、参数无效或队列繁忙；不保证已经发声。
// Playback returns 1 when accepted, or 0 when unavailable, invalid or busy; acceptance does not guarantee audible output.
// 音量为有限的 0 至 1，叠加原生音库增益和宿主音量；名称仅支持此表列出的内嵌事件。
// Volume must be finite and within 0 through 1, multiplied by native bank gain and host volume; names select embedded events only.
// 普通线程和宿主回调均可调用；禁止从 DllMain 调用。调用返回后不保留模组的数据或指针。
// Call from normal threads or host callbacks, never DllMain. No mod data or pointers survive the call.


// 模组通过唯一 GetApi 入口取得全部操作，所有功能均属于同一张表。
// Mods obtain every operation through the single GetApi entry and one shared table.
// 绘制和编辑器操作须在渲染回调内调用；其余操作可从工作线程调用，回调不得跨模组卸载存活。
// Drawing and editor operations require render callbacks; other operations may run on workers, and callbacks must not outlive mod unloading.
// 滚动坐标使用菜单设计单位；BOTTOM 强制到底，FOLLOW_BOTTOM 在首次显示或已在底部时跟随。
// Scroll coordinates use menu design units; BOTTOM forces the end, while FOLLOW_BOTTOM follows initially or when already at the bottom.
// 用户向上滚动会暂停跟随，回到底部会恢复；STOP_FOLLOWING 保留当前位置。
// Scrolling upward pauses following; returning to the bottom resumes it. STOP_FOLLOWING retains the current position.
typedef enum CrimsonTabScrollMode {
    CRIMSON_SCROLL_OFFSET = 0,
    CRIMSON_SCROLL_BOTTOM = 1,
    CRIMSON_SCROLL_FOLLOW_BOTTOM = 2,
    CRIMSON_SCROLL_STOP_FOLLOWING = 3
} CrimsonTabScrollMode;

typedef struct CrimsonTabScrollState {
    uint32_t struct_size;
    float offset;
    float maximum;
    float viewport;
    uint8_t visible;
    uint8_t at_bottom;
    uint8_t following;
    uint8_t initialized;
} CrimsonTabScrollState;

typedef int (*CrimsonModMenuScrollTabFn)(const char* mod_id, const char* tab_key, CrimsonTabScrollMode mode, float offset);
typedef int (*CrimsonModMenuGetTabScrollFn)(const char* mod_id, const char* tab_key, CrimsonTabScrollState* state);

// 托管模组日志 API（按模组隔离目录、默认宿主格式与 5 份保留轮转、后台异步写盘）
// Host-managed mod logging API (per-mod directory, host format and 5-file retention by default, async writes)

typedef enum CrimsonLogLevel {
    CRIMSON_LOG_TRACE = 0,
    CRIMSON_LOG_DEBUG = 1,
    CRIMSON_LOG_INFO  = 2,
    CRIMSON_LOG_WARN  = 3,
    CRIMSON_LOG_ERROR = 4
} CrimsonLogLevel;

typedef enum CrimsonModLogFlags {
    CRIMSON_MOD_LOG_DEFAULT           = 0,
    CRIMSON_MOD_LOG_MIRROR_HOST       = 1u << 0,
    CRIMSON_MOD_LOG_FLUSH_IMMEDIATELY = 1u << 1
} CrimsonModLogFlags;

typedef struct CrimsonModLogConfig {
    uint32_t struct_size;
    // 保留的日志文件数量；0 表示使用宿主默认值 5（范围 1..100）
    // Number of retained log files; 0 selects the host default of 5 (range 1..100)
    uint32_t max_files;
    // 最低记录等级（低于此等级的日志会被忽略）
    // Minimum log level to write (entries below this level are dropped)
    CrimsonLogLevel min_level;
    // CrimsonModLogFlags 组合标志位
    // Bitmask of CrimsonModLogFlags
    uint32_t flags;
} CrimsonModLogConfig;

// 抽象内存与签名扫描 API（IDA 掩码/多备选/原始字节、PE 节、.pdata 函数边界、RIP 解析、RTTI vtable）
// Abstract memory and signature scanner API (IDA wildcards/alternatives/raw bytes, PE sections, .pdata function bounds, RIP resolution, RTTI vtable)

typedef enum CrimsonScanStatus {
    CRIMSON_SCAN_STATUS_OK               = 0,
    CRIMSON_SCAN_STATUS_INVALID_ARGUMENT = 1,
    CRIMSON_SCAN_STATUS_MODULE_NOT_FOUND = 2,
    CRIMSON_SCAN_STATUS_SECTION_NOT_FOUND = 3,
    CRIMSON_SCAN_STATUS_INVALID_PATTERN  = 4,
    CRIMSON_SCAN_STATUS_INVALID_RANGE    = 5,
    CRIMSON_SCAN_STATUS_NOT_FOUND        = 6,
    CRIMSON_SCAN_STATUS_NOT_UNIQUE       = 7,
    CRIMSON_SCAN_STATUS_CONTRACT_FAILED  = 8
} CrimsonScanStatus;

typedef enum CrimsonScanScope {
    CRIMSON_SCAN_SCOPE_EXECUTABLE    = 0,
    CRIMSON_SCAN_SCOPE_READONLY_DATA = 1,
    CRIMSON_SCAN_SCOPE_WRITABLE_DATA = 2,
    CRIMSON_SCAN_SCOPE_ALL_SECTIONS  = 3,
    CRIMSON_SCAN_SCOPE_SECTION_NAME  = 4,
    CRIMSON_SCAN_SCOPE_ADDRESS_RANGE = 5
} CrimsonScanScope;

typedef enum CrimsonScanFlags {
    CRIMSON_SCAN_DEFAULT                = 0,
    CRIMSON_SCAN_REQUIRE_UNIQUE         = 1u << 0,
    CRIMSON_SCAN_REQUIRE_FUNCTION_START = 1u << 1,
    CRIMSON_SCAN_CONTAINING_FUNCTION    = 1u << 2,
    CRIMSON_SCAN_FUNCTION_ENTRY_FALLBACK = 1u << 3
} CrimsonScanFlags;

typedef enum CrimsonScanResolveKind {
    CRIMSON_RESOLVE_RIP_RELATIVE        = 0,
    CRIMSON_RESOLVE_REL32_BRANCH        = 1,
    CRIMSON_RESOLVE_CONTAINING_FUNCTION = 2,
    CRIMSON_RESOLVE_FUNCTION_RANGE      = 3,
    CRIMSON_RESOLVE_CALLS_FUNCTION      = 4,
    CRIMSON_RESOLVE_CAPTURE_U8          = 5,
    CRIMSON_RESOLVE_CAPTURE_U16         = 6,
    CRIMSON_RESOLVE_CAPTURE_U32         = 7,
    CRIMSON_RESOLVE_CAPTURE_I32         = 8,
    CRIMSON_RESOLVE_CAPTURE_U64         = 9,
    CRIMSON_RESOLVE_IS_WRITABLE_DATA    = 10,
    CRIMSON_RESOLVE_IS_EXECUTABLE       = 11,
    CRIMSON_RESOLVE_IS_READABLE_DATA    = 12,
    CRIMSON_RESOLVE_IS_RTTI_LOCATOR     = 13,
    CRIMSON_RESOLVE_UNIQUE_POINTER_SLOT = 14,
    CRIMSON_RESOLVE_POINTER_INDEX      = 15,
    CRIMSON_RESOLVE_NEXT_FUNCTION      = 16,
    CRIMSON_RESOLVE_SECTION_RANGE      = 17,
    // 在可执行节与有效函数边界内统计直接调用 target（E8 rel32）的位置数量，仅唯一命中时返回 resolved_address。
    // Count direct relative calls (E8 rel32) targeting address inside executable sections and function bounds; returns resolved_address when unique.
    CRIMSON_RESOLVE_RELATIVE_CALLS     = 18
} CrimsonScanResolveKind;

typedef struct CrimsonModuleInfo {
    uint32_t struct_size;
    void* base_address;
    size_t image_size;
    uint16_t section_count;
    uint8_t has_exception_directory;
    uint8_t reserved;
} CrimsonModuleInfo;

typedef struct CrimsonScanRequest {
    uint32_t struct_size;
    // 模块名（UTF-8）；NULL 或空串表示主游戏可执行映像
    // Module name in UTF-8; NULL or empty selects the main executable image
    const char* module_name;
    CrimsonScanScope scope;
    // 当 scope 为 CRIMSON_SCAN_SCOPE_SECTION_NAME 时指定的节名（如 ".text"）
    // PE section name when scope is CRIMSON_SCAN_SCOPE_SECTION_NAME (e.g. ".text")
    const char* section_name;
    // 当 scope 为 CRIMSON_SCAN_SCOPE_ADDRESS_RANGE 时指定的 [range_start, range_end)
    // Explicit [range_start, range_end) bounds when scope is CRIMSON_SCAN_SCOPE_ADDRESS_RANGE
    const void* range_start;
    const void* range_end;
    // IDA 文本签名（支持 "??" / "C?" 通配符与 "|" 多备选），与 pattern_bytes 二选一
    // IDA text signature (supports "??" / "C?" wildcards and "|" alternatives), mutually exclusive with pattern_bytes
    const char* pattern_ida;
    // 原始字节模式与可选掩码（mask 为 NULL 表示精确匹配），与 pattern_ida 二选一
    // Raw byte pattern with optional mask (NULL mask means exact match), mutually exclusive with pattern_ida
    const uint8_t* pattern_bytes;
    const uint8_t* pattern_mask;
    size_t pattern_length;
    // 应用于命中地址的有符号字节偏移
    // Signed byte offset applied to the matched address
    int32_t result_offset;
    // CrimsonScanFlags 组合标志位
    // Bitmask of CrimsonScanFlags
    uint32_t flags;
} CrimsonScanRequest;

typedef struct CrimsonScanResult {
    uint32_t struct_size;
    CrimsonScanStatus status;
    uint32_t total_matches;
    uint32_t returned_matches;
    void* match_address;
    void* function_start;
    void* function_end;
    // 可选输出缓冲区：由调用方提供以收集多个命中地址
    // Optional caller-provided buffer to collect multiple match addresses
    void** out_matches;
    uint32_t max_matches;
} CrimsonScanResult;

typedef struct CrimsonScanResolveRequest {
    uint32_t struct_size;
    CrimsonScanResolveKind kind;
    const char* module_name;
    const void* address;
    const void* secondary_address;
    uint32_t disp_offset;
    uint32_t instruction_size;
    uint8_t expected_opcode;
    uint8_t reserved[3];
} CrimsonScanResolveRequest;

typedef struct CrimsonScanResolveResult {
    uint32_t struct_size;
    CrimsonScanStatus status;
    void* resolved_address;
    void* range_end;
    uint64_t captured_value;
} CrimsonScanResolveResult;

typedef struct CrimsonRttiVtableRequest {
    uint32_t struct_size;
    // 模块名（UTF-8）；NULL 或空串表示主游戏可执行映像
    // Module name in UTF-8; NULL or empty selects the main executable image
    const char* module_name;
    // MSVC 修饰类名（如 ".?AVMyClass@@"）
    // MSVC decorated class name (e.g. ".?AVMyClass@@")
    const char* decorated_name;
    // 可选：指定读取的槽索引（UINT32_MAX 表示不按索引读取）
    // Optional: vtable slot index to read (UINT32_MAX means do not select by index)
    uint32_t slot_index;
    // 可选：在 vtable 中反查指向此函数地址的唯一槽位
    // Optional: locate the unique vtable slot pointing to this function address
    void* slot_target;
} CrimsonRttiVtableRequest;

typedef struct CrimsonRttiVtableResult {
    uint32_t struct_size;
    CrimsonScanStatus status;
    uint32_t vtable_matches;
    uint32_t slot_count;
    uint32_t resolved_slot_index;
    void* vtable_address;
    void* slot_address;
    void* slot_function;
} CrimsonRttiVtableResult;

// 宿主托管的多模组安全 Hook API（MinHook + W^X 原子跳板链 + 导出/虚表/RTTI/扫描一体化）
// Host-managed multi-mod safe Hook API (MinHook + W^X atomic relay chains + export/vtable/RTTI/scan-and-hook)

typedef uint64_t CrimsonHookHandle;

typedef enum CrimsonHookFlags {
    CRIMSON_HOOK_DEFAULT                      = 0,
    CRIMSON_HOOK_CREATE_DISABLED              = 1u << 0,
    CRIMSON_HOOK_VTABLE_SLOT                  = 1u << 1,
    CRIMSON_HOOK_REJECT_PREEXISTING_DETOUR    = 1u << 2,
    CRIMSON_HOOK_ALLOW_NON_EXECUTABLE_TARGET  = 1u << 3,
    CRIMSON_HOOK_AUTO_DISABLE_WITH_MOD        = 1u << 4
} CrimsonHookFlags;

typedef struct CrimsonHookRequest {
    uint32_t struct_size;
    // 可选诊断名称（用于日志与链审查）
    // Optional diagnostic name (used in logs and chain inspection)
    const char* hook_name;
    // 目标函数地址或虚表槽地址（scan_and_install_hook / install_export_hook / install_rtti_vtable_hook 会自动填充）
    // Target function or vtable slot address (populated automatically by scan/export/RTTI helpers)
    void* target;
    // 模组替代函数地址
    // Replacement detour function address
    void* detour;
    // 输出原函数调用跳板指针（整个 Hook 生命周期内保持稳定有效，指向链下一节点或原函数）
    // Receives the stable call-original relay pointer (valid for the hook's lifetime, dispatching to the next hook or original)
    void** original_out;
    // 链内执行优先级：数值越大越先执行（最外层）；同优先级按安装顺序执行
    // Chain execution priority: higher runs first (outermost); equal priorities follow installation order
    int32_t priority;
    // CrimsonHookFlags 组合标志位
    // Bitmask of CrimsonHookFlags
    uint32_t flags;
} CrimsonHookRequest;

typedef struct CrimsonHookInfo {
    uint32_t struct_size;
    CrimsonHookHandle handle;
    void* target;
    void* detour;
    void* trampoline;
    int32_t priority;
    uint32_t flags;
    uint32_t chain_depth;
    uint32_t chain_index;
    uint8_t enabled;
    uint8_t is_vtable_slot;
    uint8_t had_preexisting_detour;
    uint8_t reserved;
    char target_module[64];
    char owner_mod_id[64];
    char hook_name[64];
} CrimsonHookInfo;

typedef struct CrimsonDetourInfo {
    uint32_t struct_size;
    uint8_t has_detour;
    uint8_t reserved[3];
    uint32_t overwritten_bytes;
    void* destination;
    char encoding[32];
    char destination_module[64];
} CrimsonDetourInfo;

typedef struct CrimsonHookDiagnostics {
    uint32_t struct_size;
    uint32_t total_hooks;
    uint32_t enabled_hooks;
    uint32_t total_targets;
    uint32_t shared_targets;
    uint32_t max_chain_depth;
    uint32_t inline_targets;
    uint32_t vtable_targets;
    uint32_t preexisting_detour_targets;
    int32_t last_error_code;
    char last_error_stage[32];
} CrimsonHookDiagnostics;


// 控制器物理状态；摇杆保留 XInput 原始有符号范围，扳机保留 0 至 255。
// Physical controller state; sticks retain the signed XInput range and triggers retain 0 through 255.
typedef struct CrimsonGamepadState {
    uint32_t struct_size;
    uint32_t packet;
    uint32_t buttons;
    uint8_t left_trigger;
    uint8_t right_trigger;
    int16_t left_x;
    int16_t left_y;
    int16_t right_x;
    int16_t right_y;
    uint16_t reserved;
} CrimsonGamepadState;

// 通用 INI 文档句柄；事务回调借用三个文档，只允许修改 output，返回 0 放弃提交。
// Generic INI document handles; transaction callbacks borrow three documents, may change only output, and return 0 to abort.
typedef uint64_t CrimsonIniHandle;
typedef void (*CrimsonIniVisitFn)(const char* section, const char* key, const char* value, void* context);
typedef int (*CrimsonIniUpdateFn)(CrimsonIniHandle current, CrimsonIniHandle defaults, CrimsonIniHandle output, void* context);
// 日志名称仅在回调中有效，current 表示本次会话；回调返回 0 停止枚举。
// Log names are borrowed during the callback; current identifies this session, and returning 0 stops enumeration.
typedef int (*CrimsonModLogVisitFn)(const char* file_name_utf8, uint64_t bytes, int current, void* context);

typedef enum CrimsonMemoryFlags {
    CRIMSON_MEMORY_READABLE = 1u,
    CRIMSON_MEMORY_WRITABLE = 2u,
    CRIMSON_MEMORY_EXECUTABLE = 4u
} CrimsonMemoryFlags;

// 单个已提交区域的边界与权限；end 为不包含的末地址，查询不延长对象生命周期。
// Bounds and access flags for one committed region; end is exclusive and querying does not extend object lifetime.
typedef struct CrimsonMemoryRegion {
    uint32_t struct_size;
    uint32_t flags;
    uintptr_t begin;
    uintptr_t end;
} CrimsonMemoryRegion;

// 导入表名称仅在回调内有效；按序号导入时 symbol 为空，回调返回 0 停止枚举。
// Import names live only during the callback; ordinal imports have a null symbol, and returning 0 stops enumeration.
typedef int (*CrimsonImportVisitFn)(const char* import_module, const char* symbol, uint16_t ordinal, void** slot, void* context);

// 注册图层的宿主输出后端；它决定合成走哪条交换链路径，与模组拿到的绘制目标无关 ——
// 模组拿到的是录制式绘制目标（顶点与实例批次），不再有 Direct2D 渲染目标。
// Host output backend for registered layers. It selects the swap-chain composition route, not the drawing target a
// mod receives: mods draw through the recording target (vertex and instance batches), and no Direct2D render target
// is involved.
typedef enum CrimsonOverlayBackend {
    CRIMSON_OVERLAY_BACKEND_UNKNOWN = 0,
    CRIMSON_OVERLAY_BACKEND_PRESENT = 1,
    CRIMSON_OVERLAY_BACKEND_DIRECT_COMPOSITION = 2
} CrimsonOverlayBackend;

// 路径点：屏幕像素坐标，折线描边与多边形填充共用同一结构。
// A path point in screen pixels, shared by polyline strokes and polygon fills.
// 相邻元素构成一条线段，点集只在同步提交期间借用，调用返回后不再读取。
// Each adjacent pair of elements forms one segment; the point set is borrowed only during synchronous
// submission and is never read after the call returns.
typedef struct CrimsonPathPoint {
    float x;
    float y;
} CrimsonPathPoint;

typedef struct CrimsonDrawMeshVertex {
    float x, y;
    CrimsonColorRGBA color;
    float u, v;
} CrimsonDrawMeshVertex;


// 启用：命令与嵌套指针仅在同步提交期间借用。
// Active. Commands and nested pointers are borrowed only during synchronous submission.
typedef enum CrimsonDrawKind {
    CRIMSON_DRAW_TEXT_UTF8 = 1, CRIMSON_DRAW_TEXT_WIDE,
    CRIMSON_DRAW_LINE, CRIMSON_DRAW_RECT, CRIMSON_DRAW_FILL_RECT,
    CRIMSON_DRAW_ROUNDED_RECT, CRIMSON_DRAW_FILL_ROUNDED_RECT,
    CRIMSON_DRAW_ELLIPSE, CRIMSON_DRAW_FILL_ELLIPSE, CRIMSON_DRAW_BGRA,
    CRIMSON_DRAW_FILL_RECT_GRADIENT = 11,
    CRIMSON_DRAW_PATH_FILL = 12,
    CRIMSON_DRAW_PATH_STROKE = 13,
    // 状态、图层与图像类型追加在路径类型之后：既有值不重编号，旧宿主在 CRIMSON_DRAW_PATH_STROKE 处结束范围检查，
    // 遇到 14 至 CRIMSON_DRAW_KIND_MAX 会拒绝该命令、整批返回 0，调用方据此回退到不带状态的分段绘制。
    // State, layer and image kinds append after the path kinds: existing values keep their numbers and an older host
    // ends its range check at CRIMSON_DRAW_PATH_STROKE, rejecting 14 through CRIMSON_DRAW_KIND_MAX for the whole
    // batch, which tells the caller to draw the same content without state.
    // 状态：与当前裁剪相交的裁剪盒，由 CRIMSON_DRAW_STATE_POP 弹出。
    // State: a clip box intersected with the active clip, popped by CRIMSON_DRAW_STATE_POP.
    CRIMSON_DRAW_STATE_CLIP = 14,
    // 状态：弹出最近压入的裁剪、变换或不透明度。空栈上的弹出按路线不同：实例批次忽略它（不产生实例，
    // 批次照常接受）；公开提交走直通绘制目标时会预先校验整批状态栈，不匹配的弹出让整批返回 0。
    // 所以模组不应依赖“空弹出被忽略”，两条路线对同一批命令的结果可能不同。
    // State: pop the innermost clip, transform or opacity. An unmatched pop differs by route: the instance batch
    // ignores it (no instance, batch still accepted), while a public submission on a direct drawing target
    // validates the whole state stack up front and returns 0 for the batch. Mods must not rely on an empty pop
    // being ignored, because the two routes can disagree on the same batch.
    CRIMSON_DRAW_STATE_POP = 15,
    // 状态：与当前变换复合的仿射变换，子变换先作用于几何；参数取 state[0..5]。
    // State: an affine transform composed with the active one, applying the child transform to geometry first;
    // state[0..5] carry m11, m12, m21, m22, dx and dy.
    CRIMSON_DRAW_STATE_TRANSFORM = 16,
    // 状态：把后续图元 alpha 乘以 state[0]，范围限制到 0..1；当前不会隔离重叠图元后再作组合成。
    // State: multiply later primitive alpha by state[0], clamped to 0..1; overlapping primitives are not isolated for group compositing.
    CRIMSON_DRAW_STATE_OPACITY = 17,
    // 文本编辑器：用既有编辑器句柄绘制，不新建生命周期。
    // Text editor: draws through an existing editor handle with no second lifetime.
    CRIMSON_DRAW_EDITOR = 18,
    // 图层作用域：两条路径都接受，都不因滤镜而拒绝整批。
    // A layer scope: both drawing routes accept it and neither refuses the batch over its filters.
    // 实例批次把图层边界渲染进离屏目标，并在同一处合成滤镜（模糊、投影、色彩矩阵、着色与噪点）；D3D11 与
    // D3D12 都已接入。直通绘制目标通过它自己的带滤镜压栈执行同样的滤镜；执行不了时按不带滤镜绘制
    // （paint.flags 位 1 置位时改为跳过该层），而不是拒绝整批，宿主尽力记录一条日志。
    // The instance batch renders the layer bounds into an offscreen target and composites the filters there (blur,
    // shadow, colour matrix, tint and noise) on D3D11 and D3D12 alike. A direct drawing target runs the same filters
    // through its filtered layer push, and where it cannot, draws the layer unfiltered (or skips it when paint.flags
    // bit 1 asks for that) rather than refusing the batch; the host logs one line where it can.
    // 滤镜只属于图层：模糊不是绘制类型，也不是单条命令的参数。
    // Filters belong to the layer alone: blur is neither a draw kind nor a single-command parameter.
    // 上限：CRIMSON_MAX_LAYER_DEPTH 层嵌套超过时整批返回 0；滤镜数量超过 CRIMSON_MAX_LAYER_FILTERS 时不读任何
    // 滤镜、整条链作废，图层按不带滤镜绘制。
    // Caps: exceeding CRIMSON_MAX_LAYER_DEPTH nested layers returns 0 for the batch; more than
    // CRIMSON_MAX_LAYER_FILTERS filters reads no filter at all, drops the whole chain and draws the layer
    // unfiltered.
    // 畸形滤镜链在两条路线上行为一致：struct_size 小于 radius 字段的偏移、edge 越界、filters 为空或数量超限，
    // 整条链作废，图层按不带滤镜绘制并只记录一条日志，整批照常接受。短 struct_size 的旧版结构按已覆盖字段
    // 读取，未覆盖的 edge 取镜像、matrix_amount 取 1，旧调用方行为不变。
    // A malformed filter chain behaves identically on both routes: struct_size below the radius offset, an
    // out-of-range edge, null filters or a count past the cap drops the whole chain, draws the layer unfiltered
    // with one logged line and still accepts the batch. An older, shorter struct is read only up to the fields it
    // covers, with the uncovered edge defaulting to mirror and matrix_amount to 1, so old callers keep working.
    // include_game_frame 非零会请求游戏帧底图：Present 后端（被钩住的 D3D11/D3D12 呈现路径）已接通——绘制前
    // 把本帧后台缓冲整帧拷进宿主自有纹理，图层渲染时铺进层目标，滤镜因此连游戏画面一起处理（背景模糊）；
    // 本帧副本取不到或格式不符（如 HDR PQ）时该层按既有降级口径处理（内容直接画进父目标或按声明跳过），
    // 不拒整批。其余后端没有可读副本，含该请求的整批返回 0，两条路径共用同一个判断并各只记录一次日志。
    // A nonzero include_game_frame requests the game frame as a backdrop: the Present backend (the hooked
    // D3D11/D3D12 present path) is connected — the current back buffer is copied whole into a host-owned texture
    // before drawing and seeded into the layer target at render time, so filters process the game frame too
    // (backdrop blur). When this frame's copy is unavailable or the format disagrees (e.g. HDR PQ), the layer
    // takes the existing degrade path (content straight into the parent target, or skipped as declared) and the
    // batch is not refused. Other backends have no readable copy, so a batch carrying the request returns 0;
    // both routes share the one check and each logs once.
    CRIMSON_DRAW_LAYER_BEGIN = 19,
    // 结束最近的图层；没有打开的图层时整批返回 0。
    // Ends the innermost layer; with no open layer the whole batch returns 0.
    CRIMSON_DRAW_LAYER_END = 20,
    // 离屏作用域：实例批次路线（D3D11 与 D3D12 后端）已实现，直通绘制目标仍拒绝整批并记录
    // OffscreenNeedsBatch。paint.surface 取可写表面名 "@aux" 或 "@aux2"（"@background" 只读，对它开始
    // 作用域整批返回 0；未知名称同样返回 0）。作用域把后续命令重定向到该命名表面——一张与主目标同尺寸
    // 同格式、跨帧复用的可渲染目标，尺寸或格式变化时重建（内容随之失效）。paint.flags 位 0
    // （CRIMSON_PAINT_CLEAR）置位时作用域开始按 color 清屏，颜色按预乘 BGRA 原样写入；不置位则保留上一帧
    // 内容。命令包围框被忽略。作用域与图层共用一个嵌套栈，深度超过 CRIMSON_MAX_LAYER_DEPTH 整批返回 0，
    // 弹出必须匹配最内层作用域类型，错配整批返回 0。作用域不压裁剪/变换/不透明度状态，STATE_POP 在作用域
    // 内外同口径。取不到表面时按图层退化同口径：内容直接画进父目标并只记录一次日志。
    // An offscreen scope: implemented on the instance-batch route (D3D11 and D3D12 backends); a direct drawing
    // target still refuses the whole batch and logs OffscreenNeedsBatch. paint.surface takes a writable surface
    // name, "@aux" or "@aux2" ("@background" is read-only: beginning a scope on it returns 0 for the whole
    // batch, and so does an unknown name). The scope redirects later commands to that named surface — a
    // render target the same size and format as the main target, reused across frames and rebuilt when the
    // size or format changes (content invalidated with it). When paint.flags bit 0 (CRIMSON_PAINT_CLEAR) is
    // set, the scope clears the surface to color on begin, written verbatim as premultiplied BGRA; without it
    // the previous frame's content stays. The command bounding box is ignored. Scopes and layers share one
    // nesting stack: exceeding CRIMSON_MAX_LAYER_DEPTH returns 0 for the whole batch, and a pop must match
    // the innermost scope's kind or the whole batch returns 0. A scope pushes no clip/transform/opacity
    // state, so STATE_POP behaves the same inside and outside a scope. When the surface cannot be created,
    // the same degrade rule as a layer applies: the content draws straight into the parent target with one
    // logged line.
    CRIMSON_DRAW_OFFSCREEN_BEGIN = 21,
    // 离屏作用域结束：后续命令回到上一层目标。没有打开的离屏作用域、或最内层作用域是图层时整批返回 0。
    // Ends the offscreen scope so later commands return to the previous target. With no open offscreen scope,
    // or with a layer innermost, the whole batch returns 0.
    CRIMSON_DRAW_OFFSCREEN_END = 22,
    // 表面采样：实例批次路线已实现，直通绘制目标仍拒绝整批。把命名表面的一块区域当位图画进当前目标：
    // 目标矩形取命令包围框（按当前变换落到设备空间，与普通图元同一条烘培路径，裁剪与不透明度同样生效）；
    // 采样源取 paint.surface_source 的像素矩形，全零或退化取整张表面，越界部分夹回表面内，完全落在表面
    // 之外时跳过本次绘制；paint.surface_rotation 绕目标中心逆旋转（弧度），走与旋转位图同一条精确路径；
    // 乘算色取 command.tint，与 CRIMSON_DRAW_BGRA 同口径——tint.a 为零表示不着色（白色、满不透明度），
    // 否则 rgb 乘算、a 作为不透明度；混合模式取 paint.blend_mode。paint.surface 取 "@aux" 或 "@aux2"；
    // "@background" 采样游戏帧：Present 后端已把绘制前拷下的整帧副本接进表面采样器（与 include_game_frame
    // 图层底图同一份副本），表面尺寸即副本尺寸，本帧副本取不到或格式与目标不一致时跳过本次采样并只记录
    // 一次日志、不拒整批；其余后端没有可读副本，含该名称的整批返回 0。未知名称同样返回 0。采样正被渲染的
    // 表面是非法反馈环，该次绘制被跳过并只记录一次日志；采样从未 begin 过的表面得到一张全透明表面，
    // 等效于不画。
    // Surface sampling: implemented on the instance-batch route; a direct drawing target still refuses the
    // whole batch. Draws a region of a named surface into the current target as a bitmap: the destination rect
    // is the command bounding box (landed in device space through the active transform, the same baking path
    // as ordinary primitives, so clips and opacity apply too); the sampling source is paint.surface_source as
    // a pixel rect, all zero or degenerate taking the whole surface, out-of-range parts clamped back inside,
    // and a source lying entirely outside the surface skips the draw; paint.surface_rotation counter-rotates
    // about the destination centre in radians along the same exact path as a rotated bitmap; the multiply tint
    // is command.tint with the CRIMSON_DRAW_BGRA rule — a zero tint.a means no tint (white at full opacity),
    // otherwise rgb multiplies and a is the opacity; the blend mode comes from paint.blend_mode.
    // paint.surface takes "@aux" or "@aux2"; "@background" samples the game frame — the Present backend now
    // wires the whole-frame copy taken before drawing into the surface sampler (the same copy that seeds
    // include_game_frame layer backdrops), the surface dimensions are the copy's dimensions, and when this
    // frame's copy is unavailable or its format disagrees with the target the sample is skipped with one
    // logged line and the batch is not refused; other backends have no readable copy, so a batch carrying
    // that name returns 0, and an unknown name returns 0 too. Sampling the surface currently being rendered
    // is an illegal feedback loop: that draw is skipped with one logged line; sampling a surface that was
    // never begun yields a fully transparent surface, equivalent to drawing nothing.
    CRIMSON_DRAW_SURFACE_REGION = 23,
    // Mesh：带逐角 uv 与逐角颜色的三角网，两条绘制路线都接受 —— 实例批次（GPU 路径）与直通绘制目标各有
    // 三角形发射器，走同一条 kind 8 实例发射：直通目标把顶点按当前变换落到设备空间、把不透明度折进逐角
    // alpha、裁剪取当前裁剪栈，因此同一条命令在两条路线上外观一致。仅当纹理在宿主图集里放不下时整批返回 0。
    // Mesh: a triangle mesh with per-corner uv and per-corner colour, accepted on both drawing routes — the
    // instance batch (the GPU route) and the direct drawing target each have a triangle emitter feeding the same
    // kind 8 instance emission. The direct target transforms vertices into device space, folds opacity into the
    // per-corner alphas and clips to the active clip stack, so one command looks identical on both routes. The
    // batch returns 0 only when the texture cannot fit in the host atlas.
    // 顶点与索引只在同步提交期间借用；每角 uv 由实例的 uv 基址编码，一个三角形一个 u。
    // Vertices and indices are borrowed during synchronous submission only; per-corner uv is encoded in the
    // instance's uv basis, one triangle at a time.
    CRIMSON_DRAW_MESH = 24,
    // GPU 椭圆裁剪作用域；边界框定义椭圆，使用 CRIMSON_DRAW_STATE_POP 退出。
    // GPU ellipse clip scope; its bounds define the ellipse and CRIMSON_DRAW_STATE_POP exits the scope.
    CRIMSON_DRAW_STATE_CLIP_ELLIPSE = 25,
    // GPU 闭合多边形裁剪作用域；path_points 提供顶点，使用 CRIMSON_DRAW_STATE_POP 退出。
    // GPU closed polygon clip scope; path_points supplies its vertices and CRIMSON_DRAW_STATE_POP exits the scope.
    CRIMSON_DRAW_STATE_CLIP_PATH = 26,
    // 常驻图像：按宿主登记的图像标识绘制，不携带像素，因此不会重传。
    // A resident image drawn by its host-side identity. It carries no pixels, so nothing is re-uploaded.
    // 与 CRIMSON_DRAW_BGRA 的区别是唯一需要记住的一点：
    // CRIMSON_DRAW_BGRA 每次提交都带着完整像素，宿主每一帧都要把它重新上传进图集，因此只适合一次性小图；
    // CRIMSON_DRAW_IMAGE 只在 create_image 时上传一次，之后每帧只有一条命令，适合行材质这类反复绘制的图像。
    // The one difference worth remembering: CRIMSON_DRAW_BGRA carries the full pixel block on every submission, so
    // the host re-uploads it into the atlas every frame and it suits one-off small images only, while
    // CRIMSON_DRAW_IMAGE uploads once in create_image and costs one command per frame afterwards, which is what
    // repeatedly drawn artwork such as row materials needs.
    // 图像标识取 create_image 的返回值，由 destroy_image 释放；使用已释放的标识整批返回 0。
    // The identity comes from create_image and is released by destroy_image; a released identity makes the whole
    // batch return 0.
    // 源矩形取 source_left/top/right/bottom（退化取整图），乘算色取 tint（tint.a 为零不着色），
    // 不透明度取 image_opacity（收敛到 0..1）。
    // The source box is source_left/top/right/bottom with a degenerate box taking the whole image, the multiply
    // tint is tint (a zero tint.a means no tint) and the opacity is image_opacity, clamped to 0..1.
    // 两条路径都画出真实像素：直通目标与实例批次各自按同一套字段合成，同一条命令在两边得到同一个颜色。
    // Both paths draw real pixels: the direct target and the instance batch composite the same fields, so one
    // command yields the same colour on either.
    // 唯一的失败是“这台宿主给不出这张常驻图像的像素”（例如接收器没有实例批次可供登记）：此时含本条命令的
    // 整批返回 0。这就是需要检查的那一个信号：submit_draw_commands 返回 0 即表示整批没有画，含本条命令在内的
    // 任何一条都没有画一部分，也不会被静默跳过；宿主尽力只记录一条诊断日志。调用方据此改画 CRIMSON_DRAW_BGRA。
    // The only failure is a host that cannot supply this resident image's pixels (for instance a sink with no
    // instance batch to register into): the whole batch then returns 0. That is the single signal to check —
    // submit_draw_commands returning 0 means nothing from the batch was drawn, no command was partly drawn and
    // none was skipped silently, and the host logs one diagnostic line where it can. Fall back to
    // CRIMSON_DRAW_BGRA on that result.
    CRIMSON_DRAW_IMAGE = 27
} CrimsonDrawKind;

#define CRIMSON_DRAW_MAX_COMMANDS 32768u
// 单条路径命令允许的最大点数；点数超过上限时宿主拒绝整批并返回 0。
// Maximum point count for one path command; a larger list makes the host reject the whole batch and return 0.
// 绘制类型范围检查上界，必须与当前枚举的最后一个值保持一致。
// Upper bound for draw-kind validation, kept in sync with the final current enum value.
#define CRIMSON_DRAW_KIND_MAX CRIMSON_DRAW_IMAGE
#define CRIMSON_MAX_LAYER_DEPTH 8u
#define CRIMSON_MAX_CLIP_DEPTH 8u
#define CRIMSON_MAX_CLIP_PATH_DEPTH 4u
// 多边形裁剪的单路径顶点上限；超出时整批拒绝。
// Maximum vertices in one polygon clip; exceeding it rejects the full batch.
#define CRIMSON_DRAW_MAX_CLIP_PATH_POINTS 32u
#define CRIMSON_MAX_LAYER_FILTERS 3u
// 图层滤镜暂存的设计预算（2048x2048 RGBA8，约 16 MiB）。宿主当前不据此拒绝任何图层：滤镜目标按图层
// 实际尺寸分配，因此比这个预算更大的图层会按原尺寸滤镜，占用与其面积成正比；需要封顶时由调用方自己限制
// 图层边界。
// Design budget for the layer filter scratch (2048x2048 RGBA8, about 16 MiB). The host does not refuse any layer on
// account of it: filter targets are allocated at the layer's real size, so a layer larger than this budget is
// filtered at full size and costs memory proportional to its area. A caller that needs a ceiling clamps its own
// layer bounds.
#define CRIMSON_LAYER_SCRATCH_BYTES (2048u * 2048u * 4u)
#define CRIMSON_DRAW_MAX_PATH_POINTS 1024u
#define CRIMSON_DRAW_MAX_STROKE_POINTS 65536u
// 模糊在图层边界外的取样方式。
// How a blur samples outside the layer bounds.
typedef enum CrimsonBlurEdge {
    CRIMSON_BLUR_EDGE_CLAMP = 0,
    CRIMSON_BLUR_EDGE_MIRROR = 1,
    CRIMSON_BLUR_EDGE_WRAP = 2
} CrimsonBlurEdge;

// 层滤镜类型；模糊等效果只在这里出现，从不是绘制类型，也不是单条命令的参数。
// Layer filter kinds; blur and its peers appear only here, never as a draw kind and never as a single-command
// parameter.
typedef enum CrimsonLayerFilterKind {
    CRIMSON_LAYER_BLUR = 0,
    CRIMSON_LAYER_SHADOW = 1,
    CRIMSON_LAYER_COLOR_MATRIX = 2,
    CRIMSON_LAYER_TINT = 3,
    CRIMSON_LAYER_NOISE = 4
} CrimsonLayerFilterKind;

// 一条滤镜；struct_size 由调用方填写，宿主只读该长度覆盖的字段，因此结构可以在后续版本加长。
// One filter; the caller fills struct_size and the host reads only the fields that length covers, so the
// structure can grow in a later version.
typedef struct CrimsonLayerFilter {
    uint32_t struct_size;
    int32_t kind;               // CrimsonLayerFilterKind
    // 模糊半径，逻辑像素；quality 为 0 至 1 的采样旋钮，edge 取 CrimsonBlurEdge。
    // Blur radius in logical pixels; quality is the 0 to 1 sampling knob and edge is a CrimsonBlurEdge.
    float radius;
    float quality;
    int32_t edge;
    // 投影偏移与扩张，逻辑像素；color 为投影色或着色色，直通 alpha。
    // Shadow offset and spread in logical pixels; color is the shadow or tint colour in straight alpha.
    float offset[2];
    float spread;
    CrimsonColorRGBA color;
    // 5x4 颜色矩阵（5 行 4 列），行主序：前四行是 R/G/B/A 输出通道对 (R,G,B,A) 输入的系数，
    // 最后一行（下标 16 到 19）是加性偏移；matrix_amount 为 0 至 1 的混合比。
    // 5x4 colour matrix (5 rows, 4 columns), row major: the first four rows hold the R/G/B/A output
    // coefficients over (R,G,B,A) inputs, the last row (indices 16 to 19) is the additive offset;
    // matrix_amount blends from 0 to 1.
    float matrix[20];
    float matrix_amount;
    // 噪点强度 0 至 1 与种子。
    // Noise strength from 0 to 1 and its seed.
    float amount;
    uint32_t seed;
} CrimsonLayerFilter;

// 图层参数；bounds 必需，滤镜数组在同步提交期间借用。
// Layer parameters; the bounds are required and the filter array is borrowed during synchronous submission.
typedef struct CrimsonLayerEffect {
    uint32_t struct_size;
    // 逻辑范围，与当前裁剪及设备边界相交后使用。
    // Logical bounds, intersected with the active clip and the device bounds.
    float left, top, right, bottom;
    // 层不透明度，收敛到 0 至 1。
    // Layer opacity, clamped to 0 to 1.
    float opacity;
    uint32_t filter_count;
    const CrimsonLayerFilter* filters;
    // 0 只采样已经画好的内容，永不会失败；1 同时采样游戏画面，可能失败——Present 后端已接通（本帧副本铺进
    // 层目标当底图），副本取不到或格式不符时该层按声明的回退降级而不是整批失败；其余后端整批返回 0。
    // 0 requests only previously drawn content and never fails; 1 also requests the game frame and may fail —
    // the Present backend is connected (this frame's copy is seeded into the layer target as the backdrop), and
    // when the copy is unavailable or the format disagrees the layer degrades per its declared fallback instead
    // of failing the batch; other backends return 0 for the whole batch.
    int32_t include_game_frame;
} CrimsonLayerEffect;

// 绘制参数块：按 struct_size 判断字段是否存在，字段只在表尾追加。
// The paint block: struct_size decides which fields exist and fields only append at the tail.
// 混合模式：随 paint 携带，按预乘 alpha 计算，因此界面、位图与字形共用一条合成公式。
// Blend modes travel in paint and work on premultiplied alpha, so UI, bitmaps and glyphs share one formula.
typedef enum CrimsonBlendMode {
    CRIMSON_BLEND_NORMAL = 0,
    CRIMSON_BLEND_MULTIPLY = 1,
    CRIMSON_BLEND_SCREEN = 2,
    CRIMSON_BLEND_ADD = 3,
    CRIMSON_BLEND_DST_OUT = 4,
    CRIMSON_BLEND_DST_IN = 5,
    CRIMSON_BLEND_SRC_IN = 6,
    CRIMSON_BLEND_CLEAR = 7,
    CRIMSON_BLEND_SRC = 8,
    CRIMSON_BLEND_DST = 9,
    CRIMSON_BLEND_DST_OVER = 10,
    CRIMSON_BLEND_SRC_OUT = 11,
    CRIMSON_BLEND_SRC_ATOP = 12,
    CRIMSON_BLEND_DST_ATOP = 13,
    CRIMSON_BLEND_XOR = 14,
    CRIMSON_BLEND_MAX = CRIMSON_BLEND_XOR
} CrimsonBlendMode;

// 渐变模式与平铺：0 保持既有轴向行为。
// Gradient mode and tiling; 0 keeps the existing axis behaviour.
typedef enum CrimsonGradientMode {
    CRIMSON_GRADIENT_AXIS = 0,
    CRIMSON_GRADIENT_LINEAR = 1,
    CRIMSON_GRADIENT_RADIAL = 2,
    CRIMSON_GRADIENT_CONIC = 3
} CrimsonGradientMode;

typedef enum CrimsonGradientTiling {
    CRIMSON_GRADIENT_CLAMP = 0,
    CRIMSON_GRADIENT_REPEAT = 1,
    CRIMSON_GRADIENT_MIRROR = 2
} CrimsonGradientTiling;

typedef struct CrimsonDrawPaint {
    uint32_t struct_size;
    // 混合模式，0 为预乘覆盖；非零值取 CrimsonBlendMode，留给实现了混合的后端。
    // Blend mode, 0 for premultiplied source-over; nonzero values are CrimsonBlendMode entries for backends that
    // implement blending.
    int32_t blend_mode;
    // 渐变模式与平铺，0 保持既有轴向行为。
    // Gradient mode and tiling, 0 keeping the existing axis behaviour.
    int32_t gradient_mode;
    int32_t gradient_tiling;
    float gradient_angle;
    float gradient_repeat_scale;
    float gradient_repeat_offset;
    // 图层描述，只由 CRIMSON_DRAW_LAYER_BEGIN 读取；滤镜在两条路径上都执行，取不到滤镜能力的绘制目标
    // 按不带滤镜绘制（或按 flags 位 1 跳过该层），而不是拒绝整批。
    // The layer descriptor is read only by CRIMSON_DRAW_LAYER_BEGIN; its filters run on both routes, and a drawing
    // target without filter support draws the layer unfiltered (or skips it when flags bit 1 is set) instead of
    // refusing the batch.
    const CrimsonLayerEffect* layer;
    // 命名表面：离屏作用域与表面区域读取。宿主名称集合为 "@aux"、"@aux2" 与只读的 "@background"。
    // The named surface, read by the offscreen scope and the surface region. The host name set is "@aux",
    // "@aux2" and the read-only "@background".
    const char* surface;
    // 表面区域的采样源，像素坐标的 left、top、right、bottom；全零表示整张表面。
    // The surface region's sampling source as left, top, right and bottom in pixels; all zero takes the whole
    // surface.
    float surface_source[4];
    // 绕目标区域中心的逆旋转角，弧度，用于旋转缩略图与镜像反射。
    // Counter-rotation about the destination centre in radians, for rotated thumbnails and reflections.
    float surface_rotation;
    // 标志位：位 0 表示离屏作用域开始时按 color 清屏；位 1 只由图层命令读取，表示后端无法执行滤镜时
    // 跳过该层，而不是不带滤镜绘制。
    // Flags: bit 0 clears the offscreen surface to color when the scope begins; bit 1 is read only by the layer
    // command and asks it to skip the layer when the backend cannot run its filters rather than draw it unfiltered.
    uint32_t flags;
    // 非零值启用两色渐变；适用于填充图形与路径描边。
    // A nonzero value enables a two-stop gradient for filled shapes and stroked paths.
    uint32_t gradient_enabled;
} CrimsonDrawPaint;

// 离屏作用域清屏标志。
// The offscreen scope clear flag.
#define CRIMSON_PAINT_CLEAR 1u
// 图层命令的回退标志：位 1 让后端在无法执行滤镜时跳过该层。
// The layer command's fallback flag: bit 1 skips the layer when the backend cannot run its filters.
#define CRIMSON_PAINT_LAYER_SKIP_FALLBACK 2u

// 先检查字段边界再读成员，适用于较短或较早的参数块。
// Check the field boundary before reading a member, including shorter or older paint blocks.
#define CRIMSON_PAINT_HAS(paint, member) \
    ((paint) != 0 && (paint)->struct_size >= offsetof(CrimsonDrawPaint, member) + sizeof((paint)->member))

typedef struct CrimsonDrawCommand {
    CrimsonDrawKind kind;
    // 直线使用两个端点，其余图形使用包围框。
    // Lines use two endpoints. Other shapes use a bounding box.
    // 两个路径类型以 path_points 为准，包围框只描述该点集的范围，允许退化为零宽或零高。
    // The two path kinds take their geometry from path_points; the bounding box only describes that point set
    // and may collapse to zero width or zero height.
    float left, top, right, bottom;
    float stroke_width, radius;
    CrimsonColorRGBA color;
    const char* utf8;
    const wchar_t* wide;
    const CrimsonDrawTextParams* text_style;
    const uint8_t* pixels;
    uint32_t pixel_width, pixel_height, stride, byte_count;
    // 以下两个尾字段只有 CRIMSON_DRAW_FILL_RECT_GRADIENT 读取，其他类型请保持零初始化。
    // The two trailing fields below are read only by CRIMSON_DRAW_FILL_RECT_GRADIENT; keep them zero for other kinds.
    // 渐变终点色标（起点色标为 color）。
    // Second gradient stop; color holds the first stop.
    CrimsonColorRGBA color_secondary;
    // 非零时沿垂直方向插值，零沿水平方向。
    // Nonzero interpolates vertically, zero horizontally.
    float gradient_vertical;
    // 以下两个尾字段只有 CRIMSON_DRAW_PATH_FILL 与 CRIMSON_DRAW_PATH_STROKE 读取，其他类型请保持零初始化。
    // The two trailing fields below are read only by CRIMSON_DRAW_PATH_FILL and CRIMSON_DRAW_PATH_STROKE;
    // keep them zero for other kinds.
    // 路径顶点仅在同步提交期间借用。描边上限为 CRIMSON_DRAW_MAX_STROKE_POINTS，填充上限为 CRIMSON_DRAW_MAX_PATH_POINTS。
    // Path vertices are borrowed during synchronous submission. The limit is CRIMSON_DRAW_MAX_STROKE_POINTS
    // for strokes and CRIMSON_DRAW_MAX_PATH_POINTS for fills.
    const CrimsonPathPoint* path_points;
    // 顶点个数：填充至少 3 个，描边至少 2 个；越界或空指针会让宿主拒绝整批并返回 0。
    // Vertex count: at least 3 for a fill and at least 2 for a stroke; an out-of-range count or a null list
    // makes the host reject the whole batch and return 0.
    uint32_t path_point_count;
    // 本结构只在表尾增长，既有字段的偏移、大小与含义都不变，函数表版本与 size 字段也不随之改变。
    // The structure only grows at its tail: existing field offsets, sizes and meanings are unchanged, and the
    // function table version and size fields do not change with it.
    // 从不使用两个路径类型的模组行为与之前完全一致，宿主也不会读取这两个尾字段。
    // A mod that never uses the two path kinds behaves exactly as before, and the host never reads these two
    // trailing fields for it.
    // 以下尾字段只有状态类型、CRIMSON_DRAW_EDITOR、CRIMSON_DRAW_BGRA 与 paint 读取，其他类型保持零初始化。
    // The trailing fields below are read only by the state kinds, CRIMSON_DRAW_EDITOR, CRIMSON_DRAW_BGRA and
    // paint; every other kind keeps them zero.
    // 状态参数：CRIMSON_DRAW_STATE_TRANSFORM 读满 6 个，CRIMSON_DRAW_STATE_OPACITY 只读 state[0]。
    // State parameters: CRIMSON_DRAW_STATE_TRANSFORM reads all six and CRIMSON_DRAW_STATE_OPACITY reads state[0].
    float state[6];
    // CRIMSON_DRAW_EDITOR 的句柄与可选样式，句柄来自 create_text_editor。
    // Handle and optional style for CRIMSON_DRAW_EDITOR; the handle comes from create_text_editor.
    CrimsonTextEditorHandle editor;
    const CrimsonTextEditorStyle* editor_style;
    // 位图源矩形（CRIMSON_DRAW_BGRA）：全零或退化时取整张图。
    // Bitmap source box (CRIMSON_DRAW_BGRA): an all-zero or degenerate box takes the whole image.
    float source_left, source_top, source_right, source_bottom;
    // 位图乘算色（CRIMSON_DRAW_BGRA）：tint.a 为零表示不着色。
    // Bitmap multiply tint (CRIMSON_DRAW_BGRA): a zero tint.a means no tinting.
    CrimsonColorRGBA tint;
    // 绘制参数块：混合、渐变与图层描述都在这里，按 struct_size 判断字段是否存在。
    // The paint block carries blending, gradient and the layer descriptor, with struct_size deciding which fields
    // exist.
    const CrimsonDrawPaint* paint;
    // Mesh 顶点数据仅在同步提交期间借用，每个三角形插值颜色与图像 UV。
    // Mesh vertices are borrowed during synchronous submission; each triangle interpolates colour and image UV.
    const CrimsonDrawMeshVertex* mesh_vertices;
    uint32_t mesh_vertex_count;
    const uint32_t* mesh_indices;
    uint32_t mesh_index_count;
    // 常驻图像标识（CRIMSON_DRAW_IMAGE）：create_image 的返回值，其他类型保持为零。
    // Resident image identity (CRIMSON_DRAW_IMAGE): the value returned by create_image; every other kind keeps it
    // zero.
    uint64_t image_id;
    // 常驻图像的不透明度（CRIMSON_DRAW_IMAGE），收敛到 0..1；其他类型保持为零。
    // Opacity of the resident image (CRIMSON_DRAW_IMAGE), clamped to 0..1; every other kind keeps it zero.
    float image_opacity;
} CrimsonDrawCommand;

// C 侧调用示例：一条圆头折线描边与一条三角形填充走同一次提交。
// C side sample: one round-capped polyline stroke and one filled triangle share a single submission.
// 返回 0 表示该宿主不认识 12 与 13，调用方据此把同一几何改画成直线与填充矩形。
// A zero result means the host predates kinds 12 and 13, so the caller redraws the same geometry with lines
// and fill rectangles.
//
//     const CrimsonPathPoint trail[] = {{40, 90}, {90, 40}, {140, 90}};
//     const CrimsonPathPoint wing[]  = {{60, 120}, {100, 96}, {100, 144}};
//     CrimsonDrawCommand commands[2] = {0};
//     commands[0].kind = CRIMSON_DRAW_PATH_STROKE;
//     commands[0].left = 40; commands[0].top = 40; commands[0].right = 140; commands[0].bottom = 90;
//     commands[0].stroke_width = 2.0f; commands[0].color = (CrimsonColorRGBA){249, 213, 152, 255};
//     commands[0].path_points = trail; commands[0].path_point_count = 3;
//     commands[1].kind = CRIMSON_DRAW_PATH_FILL;
//     commands[1].left = 60; commands[1].top = 96; commands[1].right = 100; commands[1].bottom = 144;
//     commands[1].color = (CrimsonColorRGBA){69, 223, 184, 255};
//     commands[1].path_points = wing; commands[1].path_point_count = 3;
//     if (!api->submit_draw_commands(commands, 2)) return 0;

typedef struct CrimsonFontInfo {
    uint32_t struct_size;
    uint64_t revision;
    wchar_t family[256];
} CrimsonFontInfo;

// 仅在回调期间借用交换链和直通队列，调整大小前释放缓冲引用。
// Borrow the swap chain and direct queue during the callback. Release buffer references before resize.
typedef struct CrimsonPresentFrame {
    uint32_t struct_size;
    int before_resize;
    void* swap_chain;
    void* direct_queue;
} CrimsonPresentFrame;
typedef void (*CrimsonPresentFn)(const char* layer_id, const CrimsonPresentFrame* frame, void* user_data);

typedef struct CrimsonDrawLayer {
    uint32_t struct_size;
    CrimsonOverlayLayer layer;
    CrimsonPresentFn present;
    const CrimsonCallbackLifetime* lifetime;
} CrimsonDrawLayer;

#if defined(CRIMSON_MOD_MENU_HOST_EXPORTS) || defined(CRIMSON_SUPPRESS_DRAW_DEPRECATION)
#define CRIMSON_RETIRED_DRAW(message)
#elif defined(_MSC_VER)
#define CRIMSON_RETIRED_DRAW(message) __declspec(deprecated(message))
#elif defined(__GNUC__)
#define CRIMSON_RETIRED_DRAW(message) __attribute__((deprecated(message)))
#else
#define CRIMSON_RETIRED_DRAW(message)
#endif

// 输出色彩空间信息：模组据此把 sRGB 颜色调整到 HDR 输出（scRGB 线性缩放或 PQ 编码）。
// Output color space info: lets mods adapt sRGB colors for HDR output (scRGB linear scaling or PQ encoding).
// 由 get_output_color_info 填充；调用方先把 struct_size 填为 sizeof(CrimsonOutputColorInfo)。
// Filled by get_output_color_info; the caller sets struct_size to sizeof(CrimsonOutputColorInfo) first.
typedef struct CrimsonOutputColorInfo {
    uint32_t struct_size;       // 调用方填入 sizeof(CrimsonOutputColorInfo)
                                // The caller fills in sizeof(CrimsonOutputColorInfo)
    uint32_t hdr_mode;          // 色彩模式：0=SDR，1=scRGB (FP16)，2=HDR10/PQ (10-bit)
                                // Color mode: 0=SDR, 1=scRGB (FP16), 2=HDR10/PQ (10-bit)
    float    paper_white_nits;  // SDR 参考白电平亮度（nits，如 200.0f）
                                // SDR reference white luminance (nits, e.g. 200.0f)
    uint32_t color_space;       // DXGI_COLOR_SPACE_TYPE；呈现后端未绑定时为 0xFFFFFFFF（未知）
                                // DXGI_COLOR_SPACE_TYPE; 0xFFFFFFFF (unknown) while the present backend is unbound
} CrimsonOutputColorInfo;

// 字体大小信息：反映宿主当前生效的最小字体大小与游戏“最小字体大小”设置。
// Font size info: reflects the host's active minimum font size and the game's minimum font size setting.
// 由 get_font_size_info 填充；调用方先把 struct_size 填为 sizeof(CrimsonFontSizeInfo)。
// Filled by get_font_size_info; the caller sets struct_size to sizeof(CrimsonFontSizeInfo) first.
typedef struct CrimsonFontSizeInfo {
    uint32_t struct_size;           // 调用方填入 sizeof(CrimsonFontSizeInfo)
                                    // The caller fills in sizeof(CrimsonFontSizeInfo)
    int32_t  min_font_size;         // 当前生效的最小字体大小（px，默认 15，范围 15–24）；所有字号按 max(原字号, min_font_size) 调整
                                    // Active minimum font size in px (default 15, range 15-24); font sizes adjust via max(base_size, min_font_size)
    int32_t  follow_game_font_size; // 非 0 表示当前跟随游戏设置，0 表示使用手动最小字体大小
                                    // Nonzero when following the game setting, 0 when using a manual minimum font size
    int32_t  game_min_font_size;    // 从游戏设置读取的 _uiMinFontSize（默认 15，范围 15–24）
                                    // The _uiMinFontSize read from game settings (default 15, range 15-24)
} CrimsonFontSizeInfo;

// 嵌入式控件绘制选项标志（用于 draw_control）
// Embedded control draw option flags (for draw_control)
typedef enum CrimsonControlDrawFlags {
    // 默认外观：绘制原生行底板、标题与右侧控件
    // Default look: draws the native row plate, title and right-side control
    CRIMSON_CONTROL_DRAW_DEFAULT       = 0,
    // 省略行背景底板（适用于模组自绘卡片内部）
    // Omit the row background plate (useful inside mod-drawn cards)
    CRIMSON_CONTROL_DRAW_NO_BACKGROUND = 1u << 0,
    // 仅绘制控件本体（不绘制左侧标题，控件按传入矩形居中或铺满）
    // Draw only the control body (omits the left title; control centers or fills the passed rect)
    CRIMSON_CONTROL_DRAW_CONTROL_ONLY  = 1u << 1,
    // 纯视觉模式：仅绘制外观，不注册命中区、不接管输入
    // Visual-only mode: draws appearance only without registering hit bounds or capturing input
    CRIMSON_CONTROL_DRAW_VISUAL_ONLY   = 1u << 2
} CrimsonControlDrawFlags;

// 嵌入式控件绘制返回状态位掩码（由 draw_control 返回）
// Embedded control draw return state bitmask (returned by draw_control)
typedef enum CrimsonControlDrawState {
    // 鼠标悬停在控件矩形内
    // Mouse is hovering inside the control rectangle
    CRIMSON_CONTROL_STATE_HOVERED    = 1u << 0,
    // 当前持有宿主共享焦点
    // Currently holds shared host focus
    CRIMSON_CONTROL_STATE_FOCUSED    = 1u << 1,
    // 本帧或上次绘制后值发生了变化
    // Value changed on this frame or since the previous draw
    CRIMSON_CONTROL_STATE_CHANGED    = 1u << 2,
    // 控件在本帧被激活（如按钮触发）
    // Control was activated on this frame (such as button press)
    CRIMSON_CONTROL_STATE_ACTIVATED  = 1u << 3,
    // 控件关联的弹窗或录制状态正在打开（如下拉列表、文件浏览器、按键录制、文本编辑）
    // An associated popup or capture state is open (dropdown, file browser, keybind capture, text edit)
    CRIMSON_CONTROL_STATE_POPUP_OPEN = 1u << 4,
    // 聚焦时玩家按下向上导航且控件未消费，提示页面将焦点移向上方元素
    // Player pressed Up while focused and the control did not consume it, signaling the page to move focus upward
    CRIMSON_CONTROL_STATE_EXIT_UP    = 1u << 5,
    // 聚焦时玩家按下向下导航且控件未消费，提示页面将焦点移向下方元素
    // Player pressed Down while focused and the control did not consume it, signaling the page to move focus downward
    CRIMSON_CONTROL_STATE_EXIT_DOWN  = 1u << 6,
    // 聚焦时玩家按下向左导航且控件未消费，提示页面将焦点移向左侧元素
    // Player pressed Left while focused and the control did not consume it, signaling the page to move focus leftward
    CRIMSON_CONTROL_STATE_EXIT_LEFT  = 1u << 7,
    // 聚焦时玩家按下向右导航且控件未消费，提示页面将焦点移向右侧元素
    // Player pressed Right while focused and the control did not consume it, signaling the page to move focus rightward
    CRIMSON_CONTROL_STATE_EXIT_RIGHT = 1u << 8
} CrimsonControlDrawState;

// 嵌入式控件绘制可选参数（传 NULL 使用默认设置）
// Optional parameters for embedded control drawing (pass NULL for defaults)
typedef struct CrimsonControlDrawOptions {
    // 调用方填入 sizeof(CrimsonControlDrawOptions)
    // Caller sets sizeof(CrimsonControlDrawOptions)
    uint32_t struct_size;
    // CrimsonControlDrawFlags 组合标志
    // Bitmask of CrimsonControlDrawFlags
    uint32_t flags;
    // 可选：左侧标题宽度占矩形总宽的比例（0 表示使用宿主默认布局）
    // Optional: ratio of left title width to total rectangle width (0 uses host default layout)
    float    label_ratio;
} CrimsonControlDrawOptions;

// 宿主原生主题调色板（供自绘页面复用原生配色）
// Host native theme palette (for custom pages to reuse native colors)
typedef struct CrimsonThemePalette {
    // 调用方填入 sizeof(CrimsonThemePalette)
    // Caller sets sizeof(CrimsonThemePalette)
    uint32_t         struct_size;
    CrimsonColorRGBA white;
    CrimsonColorRGBA gold;
    CrimsonColorRGBA yellow;
    CrimsonColorRGBA text_dim;
    CrimsonColorRGBA disabled;
    CrimsonColorRGBA panel_bg;
    CrimsonColorRGBA row_hover;
    CrimsonColorRGBA gauge_fill;
    CrimsonColorRGBA gauge_back;
    CrimsonColorRGBA gauge_border;
    CrimsonColorRGBA status_ok;
    CrimsonColorRGBA status_warning;
    CrimsonColorRGBA status_error;
} CrimsonThemePalette;

// 按键提示标志位（用于 CrimsonKeyguideDrawOptions::flags）
// Keyguide draw flags (for CrimsonKeyguideDrawOptions::flags)
typedef enum CrimsonKeyguideDrawFlags {
    CRIMSON_KEYGUIDE_DRAW_DEFAULT     = 0,
    // 强制显示聚焦高亮
    // Force focused highlight
    CRIMSON_KEYGUIDE_DRAW_FOCUSED     = 1u << 1,
    // 将按键图标置于标签右侧
    // Place key icon on the right of the label
    CRIMSON_KEYGUIDE_DRAW_ICON_RIGHT  = 1u << 2,
    // 纯视觉模式：仅绘制外观，不注册点击命中区
    // Visual-only mode: draws appearance only without registering click hit bounds
    CRIMSON_KEYGUIDE_DRAW_VISUAL_ONLY = CRIMSON_CONTROL_DRAW_VISUAL_ONLY
} CrimsonKeyguideDrawFlags;

// 原生按键提示图标或按键按钮绘制参数（用于 draw_keyguide）
// Parameters for drawing a native keyguide icon or keyguide button (for draw_keyguide)
typedef struct CrimsonKeyguideDrawOptions {
    // 调用方填入 sizeof(CrimsonKeyguideDrawOptions)
    // Caller sets sizeof(CrimsonKeyguideDrawOptions)
    uint32_t    struct_size;
    // 可选标签文本（UTF-8；为空或 NULL 时仅绘制居中按键图标，非空时绘制完整原生按键按钮）
    // Optional label text (UTF-8; NULL or empty draws only centered key icons, non-empty draws a full native keyguide button)
    const char* label;
    // 键盘虚拟键码（支持 CRIMSON_KEY_HINT_PACK_VK2..4 打包多键）
    // Keyboard virtual-key code (supports CRIMSON_KEY_HINT_PACK_VK2..4 packed multi-keys)
    uint32_t    keyboard_vk;
    // 手柄按钮掩码（支持 XInput 位及扳机 bit 16/17）
    // Gamepad button mask (supports XInput bits and trigger bits 16/17)
    uint32_t    gamepad_button;
    // CrimsonKeyguideDrawFlags 组合标志位
    // Bitmask of CrimsonKeyguideDrawFlags
    uint32_t    flags;
    // 可选长按进度 [0, 1]（<=0 表示未处于长按状态）
    // Optional hold progress in [0, 1] (<=0 means not holding)
    float       hold_progress;
} CrimsonKeyguideDrawOptions;

// 滚动条绘制参数（用于 draw_scrollbar）
// Scrollbar draw options (for draw_scrollbar)
typedef struct CrimsonScrollbarDrawOptions {
    // 调用方填入 sizeof(CrimsonScrollbarDrawOptions)
    // Caller sets sizeof(CrimsonScrollbarDrawOptions)
    uint32_t struct_size;
    // 当前滚动偏移（虚拟 1080p 像素，>= 0）
    // Current scroll offset (virtual 1080p pixels, >= 0)
    float    offset;
    // 内容总高度（虚拟 1080p 像素）
    // Total content height (virtual 1080p pixels)
    float    content_height;
    // 可视区域高度（虚拟 1080p 像素）
    // Viewport height (virtual 1080p pixels)
    float    viewport_height;
    // 标志位：支持 CRIMSON_CONTROL_DRAW_VISUAL_ONLY
    // Flags: supports CRIMSON_CONTROL_DRAW_VISUAL_ONLY
    uint32_t flags;
} CrimsonScrollbarDrawOptions;

// 页签栏绘制参数（用于 draw_tab_bar）
// Tab bar draw options (for draw_tab_bar)
typedef struct CrimsonTabBarDrawOptions {
    // 调用方填入 sizeof(CrimsonTabBarDrawOptions)
    // Caller sets sizeof(CrimsonTabBarDrawOptions)
    uint32_t           struct_size;
    // UTF-8 页签标题数组
    // Array of UTF-8 tab titles
    const char* const* titles;
    // 页签数量
    // Number of tabs
    uint32_t           tab_count;
    // 当前激活页签索引（0 起始）
    // Active tab index (0-based)
    uint32_t           active_index;
    // 标志位：支持 CRIMSON_CONTROL_DRAW_VISUAL_ONLY
    // Flags: supports CRIMSON_CONTROL_DRAW_VISUAL_ONLY
    uint32_t           flags;
} CrimsonTabBarDrawOptions;

// 分组标题标志位（用于 CrimsonSectionHeaderDrawOptions::flags）
// Section header flags (for CrimsonSectionHeaderDrawOptions::flags)
typedef enum CrimsonSectionHeaderFlags {
    CRIMSON_SECTION_HEADER_DEFAULT     = 0,
    // 允许折叠交互（绘制折叠箭头与行背景底纹）
    // Collapsible section header (draws chevron icon and row background plate)
    CRIMSON_SECTION_HEADER_COLLAPSIBLE = 1u << 0,
    // 当前处于展开状态（仅 COLLAPSIBLE 时生效）
    // Currently expanded (effective when COLLAPSIBLE is set)
    CRIMSON_SECTION_HEADER_EXPANDED    = 1u << 1,
    // 纯视觉模式：不注册点击命中区
    // Visual-only mode: draws appearance only without hit registration
    CRIMSON_SECTION_HEADER_VISUAL_ONLY = CRIMSON_CONTROL_DRAW_VISUAL_ONLY,
    // 强制显示聚焦高亮（仅 COLLAPSIBLE 时生效）
    // Force focused highlight (effective when COLLAPSIBLE is set)
    CRIMSON_SECTION_HEADER_FOCUSED     = 1u << 3
} CrimsonSectionHeaderFlags;

// 分组标题绘制参数（用于 draw_section_header）
// Section header draw options (for draw_section_header)
typedef struct CrimsonSectionHeaderDrawOptions {
    // 调用方填入 sizeof(CrimsonSectionHeaderDrawOptions)
    // Caller sets sizeof(CrimsonSectionHeaderDrawOptions)
    uint32_t    struct_size;
    // UTF-8 分组标题文本
    // UTF-8 section title text
    const char* title;
    // CrimsonSectionHeaderFlags 组合标志位
    // Bitmask of CrimsonSectionHeaderFlags
    uint32_t    flags;
} CrimsonSectionHeaderDrawOptions;

typedef struct CrimsonModMenuApiV1 {
    uint32_t api_version;
    uint32_t struct_size;
    int (*register_mod)(const CrimsonModRegistration* reg);
    int (*unregister_mod)(const char* mod_id);
    int (*set_binding_filter)(const char* mod_id, const char* tab_key, const char* item_key, const CrimsonBindingFilter* filter);
    int (*update_item)(const char* mod_id, const char* tab_key, const char* item_key, const CrimsonModSettingItem* new_item);
    CrimsonTextEditorHandle (*create_text_editor)(const char* initial_utf8, uint32_t max_bytes, int multiline);
    void (*destroy_text_editor)(CrimsonTextEditorHandle editor);
    void (*default_text_editor_style)(CrimsonTextEditorStyle* style);
    // 已弃用：保留可调用的空实现，返回零。
    // Deprecated. This callable compatibility stub returns zero.
    CRIMSON_RETIRED_DRAW("Use draw_editor")
    uint32_t (*draw_text_editor)(CrimsonTextEditorHandle editor, void* d2d1_render_target, float x, float y, float width, float height, const CrimsonTextEditorStyle* style);
    uint32_t (*get_text_editor_text)(CrimsonTextEditorHandle editor, char* buffer, uint32_t capacity);
    int (*set_text_editor_text)(CrimsonTextEditorHandle editor, const char* text_utf8);
    int (*focus_text_editor)(CrimsonTextEditorHandle editor);
    int (*update_tab_content)(const char* mod_id, const char* tab_key, const CrimsonModTabContent* new_content);
    int (*set_section_visible)(const char* mod_id, const char* tab_key, const char* section_key, int visible);
    int (*open_custom_page)(const char* mod_id, const char* page_id, const CrimsonModCustomPageCallbacks* callbacks, void* user_data);
    int (*close_custom_page)(const char* mod_id);
    int (*get_visible_items)(const char* mod_id, CrimsonVisibleItemInfo* out_items, uint32_t max_count, uint32_t* out_total_count);
    int (*is_menu_open)(void);
    // 已弃用：保留可调用的空实现，返回零。
    // Deprecated. This callable compatibility stub returns zero.
    CRIMSON_RETIRED_DRAW("Use submit_draw_commands")
    int (*draw_text_utf8)(void* d2d1_render_target, const char* text_utf8, float x, float y, float width, float height, const CrimsonDrawTextParams* params);
    // 已弃用：保留可调用的空实现，返回零。
    // Deprecated. This callable compatibility stub returns zero.
    CRIMSON_RETIRED_DRAW("Use submit_draw_commands")
    int (*draw_text_wide)(void* d2d1_render_target, const wchar_t* text_wide, float x, float y, float width, float height, const CrimsonDrawTextParams* params);
    int (*refresh)(const char* mod_id, const char* tab_key, CrimsonRefreshScope scope);
    int (*set_item_callbacks)(const char* mod_id, const char* item_key, const CrimsonItemCallbacks* callbacks);
    // 已弃用：保留可调用的空实现，返回零。
    // Deprecated. This callable compatibility stub returns zero.
    CRIMSON_RETIRED_DRAW("Use set_draw_layer")
    int (*set_overlay_layer)(const char* mod_id, const char* layer_id, const CrimsonOverlayLayer* layer);
    CrimsonDialogHandle (*show_dialog)(const char* mod_id, const CrimsonDialogOptions* options);
    int (*close_dialog)(const char* mod_id, CrimsonDialogHandle dialog);
    // 原始 v1 前缀保持布局，以下功能在同一表尾按完整成员追加。
    // Preserve the original v1 prefix layout and append complete members in the same table.
    CrimsonModMenuSetTabActionsFn set_tab_actions;
    CrimsonModMenuSetTabManagedFn set_tab_managed;
    CrimsonModMenuSetItemPresentationFn set_item_presentation;
    CrimsonModMenuSetItemIconFn set_item_icon;
    CrimsonModMenuSetTableCellStylesFn set_table_cell_styles;
    CrimsonModMenuCopyActiveLanguageFn copy_active_language;
    CrimsonModMenuOverlayStateFn overlay_state;
    // 已弃用：保留可调用的空实现，返回零。
    // Deprecated. This callable compatibility stub returns zero.
    CRIMSON_RETIRED_DRAW("Use get_font_info")
    CrimsonModMenuCopyGameFontFn copy_game_font;
    // 已弃用：保留可调用的空实现，返回零。
    // Deprecated. This callable compatibility stub returns zero.
    CRIMSON_RETIRED_DRAW("Use get_font_info")
    CrimsonModMenuGameFontRevisionFn game_font_revision;
    CrimsonModMenuEnableHostPersistenceFn enable_host_persistence;
    CrimsonModMenuGetStoredValueFn get_stored_value;
    CrimsonModMenuSetItemChartFn set_item_chart;
    CrimsonModMenuPushChartSampleFn push_chart_sample;
    CrimsonModMenuShowToastFn show_toast;
    CrimsonModMenuCancelToastFn cancel_toast;
    int (*set_hotkey_listener)(const char* mod_id, const char* listener_id, const CrimsonHotkeyListener* listener);
    int (*set_hotkey_enabled)(const char* mod_id, const char* listener_id, int enabled);
    int (*audio_is_available)(void);
    int (*play_ui_sound)(uint32_t sound, float volume);
    int (*play_ui_event)(const char* event_name, float volume);
    // 返回宿主只读字符串，宿主卸载时失效；越界返回空指针。
    // Return a host-owned read-only string until host unload; invalid indices return null.
    const char* (*ui_sound_event_name)(uint32_t sound);
    // 修改或请求退场时校验模组所有权；正文和选项均在返回前复制。
    // Updating or requesting dismissal verifies mod ownership; text and options are copied before returning.
    int (*update_toast)(const char* mod_id, CrimsonToastHandle toast, const CrimsonToast* options);
    int (*dismiss_toast)(const char* mod_id, CrimsonToastHandle toast);
    // 行提示追加在表尾，旧版较短函数表仍按 struct_size 保持可用。
    // Row tooltips append at the table tail; older shorter tables remain usable through struct_size.
    CrimsonModMenuSetItemTooltipFn set_item_tooltip;
    // 知识弹窗同样追加在表尾，不改动既有成员布局。
    // Knowledge popups also append at the table tail without touching existing member layout.
    CrimsonModMenuShowKnowledgePopupFn show_knowledge_popup;
    // 轮盘条目标志同样追加在表尾，旧版较短函数表按 struct_size 继续可用。
    // Radial item flags also append at the table tail so older shorter tables stay usable through struct_size.
    CrimsonModMenuSetItemRadialFn set_item_radial;
    // 新功能仅追加在统一表尾；通过 CRIMSON_API_HAS 检查宿主能力。
    // New features append only to the unified table; check host support with CRIMSON_API_HAS.
    CrimsonDialogHandle (*show_input_dialog)(const char* mod_id, const CrimsonInputDialogOptions* options);
    CrimsonDialogHandle (*show_multiline_input_dialog)(const char* mod_id, const CrimsonInputDialogOptions* options);
    int (*open_custom_page_ex)(const char* mod_id, const char* page_id, const CrimsonCustomPageOptions* options);
    // 启停与放弃通知使用同一函数表；既有成员偏移与注册结构保持不变。
    // Enable and discard operations use the same table, preserving existing offsets and the registration structure.
    CrimsonModMenuIsModEnabledFn is_mod_enabled;
    CrimsonModMenuSetEnabledListenerFn set_enabled_listener;
    CrimsonModMenuSetDiscardCallbackFn set_discard_callback;
    // 轮盘条目配置与运行时状态更新追加在表尾；旧宿主按 struct_size 继续保持可用。
    // Radial item options and runtime state updates append at the table tail; older hosts remain usable via struct_size.
    CrimsonModMenuSetItemRadialOptionsFn set_item_radial_options;
    CrimsonModMenuSetItemRadialStateFn set_item_radial_state;
    // 工作线程及回调均可请求；返回 1 表示已接受，隐藏页签在下次显示时应用，注销后清除。
    // Workers and callbacks may request scrolling; 1 means accepted, hidden tabs apply it on next display, and unregister clears it.
    // OFFSET 要求有限非负值，其他模式忽略 offset；同页签最后一个定位请求优先，跟随开关不会覆盖定位。
    // OFFSET requires a finite nonnegative value; other modes ignore offset. The last positioning request wins, independently of follow policy.
    CrimsonModMenuScrollTabFn scroll_tab;
    // 调用方先填写 struct_size；返回 0 表示参数无效或模组不存在，返回 1 提供最近布局状态。
    // Set struct_size before calling; 0 indicates invalid input or a missing mod, and 1 returns the latest layout state.
    CrimsonModMenuGetTabScrollFn get_tab_scroll;
    // 托管模组日志接口：追加在 v1 表尾，保持所有已编译旧模组完全兼容。
    // Host-managed mod logging: appended to the v1 table tail with full compatibility for previously compiled mods.
    int (*configure_mod_log)(const char* mod_id, const CrimsonModLogConfig* config);
    int (*log_mod_message)(const char* mod_id, CrimsonLogLevel level, const char* category_utf8, const char* message_utf8);
    int (*flush_mod_log)(const char* mod_id);
    uint32_t (*copy_mod_log_path)(const char* mod_id, char* out_path_utf8, uint32_t capacity);
    // 抽象内存与签名扫描接口：追加在 v1 表尾，未命中或不唯一时 fail closed。
    // Abstract memory and signature scanner: appended to the v1 table tail, failing closed on missing or ambiguous matches.
    int (*scan_module_info)(const char* module_name_utf8, CrimsonModuleInfo* out_info);
    int (*scan_pattern)(const CrimsonScanRequest* request, CrimsonScanResult* out_result);
    int (*scan_resolve)(const CrimsonScanResolveRequest* request, CrimsonScanResolveResult* out_result);
    int (*scan_rtti_vtable)(const CrimsonRttiVtableRequest* request, CrimsonRttiVtableResult* out_result);
    // 多模组安全托管 Hook 接口：支持同一目标链式共存、事务批量安装、导出/RTTI/扫描一体化挂钩与随模组启停联动。
    // Multi-mod safe managed Hook API: supports chained coexistence on the same target, transactional batches, export/RTTI/scan-and-hook, and mod-enable sync.
    CrimsonHookHandle (*install_hook)(const char* mod_id, const CrimsonHookRequest* request);
    // 即使失败也要检查输出句柄；非零句柄表示回滚移除失败，仍由调用方负责清理。
    // Inspect output handles even on failure: nonzero handles remain caller-owned after failed rollback removal.
    int (*install_hooks)(const char* mod_id, const CrimsonHookRequest* requests, uint32_t count, CrimsonHookHandle* out_handles);
    CrimsonHookHandle (*install_export_hook)(const char* mod_id, const char* module_name_utf8, const char* proc_name_utf8, const CrimsonHookRequest* request);
    CrimsonHookHandle (*install_rtti_vtable_hook)(const char* mod_id, const CrimsonRttiVtableRequest* rtti_request, const CrimsonHookRequest* hook_request, CrimsonRttiVtableResult* out_rtti_result);
    CrimsonHookHandle (*scan_and_install_hook)(const char* mod_id, const CrimsonScanRequest* scan_request, const CrimsonHookRequest* hook_request, CrimsonScanResult* out_scan_result);
    int (*enable_hook)(const char* mod_id, CrimsonHookHandle handle);
    int (*disable_hook)(const char* mod_id, CrimsonHookHandle handle);
    int (*set_hooks_enabled)(const char* mod_id, const CrimsonHookHandle* handles, uint32_t count, int enabled);
    int (*set_hook_priority)(const char* mod_id, CrimsonHookHandle handle, int32_t new_priority);
    int (*remove_hook)(const char* mod_id, CrimsonHookHandle handle);
    int (*remove_mod_hooks)(const char* mod_id);
    int (*get_hook_info)(CrimsonHookHandle handle, CrimsonHookInfo* out_info);
    int (*list_target_hooks)(void* target, int is_vtable_slot, CrimsonHookInfo* out_infos, uint32_t max_count, uint32_t* out_total_count);
    int (*inspect_target_detour)(const void* target, CrimsonDetourInfo* out_info);
    // 枚举指定模组（或 mod_id==NULL 时全部模组）的托管 Hook，以及全局多重 Hook 诊断摘要
    // Enumerate managed hooks for one mod (or all mods when mod_id==NULL) and query global multi-hook diagnostics
    int (*list_mod_hooks)(const char* mod_id, CrimsonHookInfo* out_infos, uint32_t max_count, uint32_t* out_total_count);
    int (*get_hook_diagnostics)(CrimsonHookDiagnostics* out_diag);
    // 已移除的帧信息查询：保留槽位只为让后面所有成员偏移保持不变，调用恒返回 0。
    // Retired frame-info query: the slot stays only so every later member keeps its offset, and the call always returns 0.
    int (*get_overlay_frame_info)(void* out_info);
    // 取得模组数据目录，宿主负责创建；每个模组的 ini、日志与其它文件同处这一层
    // Get the mod data folder, created by the host; one mod's ini, logs and other files share this level
    int (*get_mod_data_dir)(const char* mod_id, char* out_path, uint32_t capacity);
    // 解析命名空间内的相对路径，拒绝绝对路径、盘符与上跳段
    // Resolve a relative path inside the mod namespace, rejecting absolute paths, drive letters and parent segments
    int (*get_mod_file_path)(const char* mod_id, const char* relative, char* out_path, uint32_t capacity);
    CrimsonFileHandle (*file_open)(const char* mod_id, const char* relative, uint32_t mode);
    int64_t (*file_read)(CrimsonFileHandle file, void* buffer, uint32_t bytes);
    int64_t (*file_write)(CrimsonFileHandle file, const void* buffer, uint32_t bytes);
    int (*file_seek)(CrimsonFileHandle file, int64_t offset, int origin);
    int64_t (*file_size)(CrimsonFileHandle file);
    int (*file_flush)(CrimsonFileHandle file);
    void (*file_close)(CrimsonFileHandle file);
    // 同卷原子替换，先把新内容写成临时文件再整体换名
    // Atomic replace on the same volume, writing new content to a temporary file before swapping names
    int (*file_replace)(const char* mod_id, const char* temporary_relative, const char* target_relative);
    int (*file_delete)(const char* mod_id, const char* relative);
    int (*file_exists)(const char* mod_id, const char* relative);
    // 把玩家目录下的旧文件导入命名空间，overwrite 为 0 时保留已有目标
    // Import a legacy file from the player folder into the namespace, keeping an existing target when overwrite is 0
    int (*file_import_legacy)(const char* mod_id, const char* source_path, const char* target_relative, int overwrite);
    // 同命名空间内完整复制，目标存在且不覆盖时保留目标。
    // Copy a complete file within one namespace, preserving an existing target when overwrite is zero.
    int (*file_copy)(const char* mod_id, const char* source_relative, const char* target_relative, int overwrite);
    // 文档接受 UTF-8、UTF-8 BOM 或 UTF-16LE；句柄为 0 表示失败。字符串长度含结尾零，-1 表示缺失或错误。
    // Documents accept UTF-8, UTF-8 BOM or UTF-16LE; zero handles fail. String sizes include NUL, and -1 means missing or invalid.
    CrimsonIniHandle (*ini_parse)(const void* data, uint32_t bytes);
    void (*ini_release)(CrimsonIniHandle document);
    int64_t (*ini_get)(CrimsonIniHandle document, const char* section, const char* key, char* output, uint32_t capacity);
    int (*ini_visit)(CrimsonIniHandle document, CrimsonIniVisitFn visitor, void* context);
    int (*ini_set)(CrimsonIniHandle document, const char* section, const char* key, const char* value);
    int (*ini_append)(CrimsonIniHandle document, const char* text_utf8, uint32_t bytes);
    int64_t (*ini_copy_text)(CrimsonIniHandle document, char* output, uint32_t capacity);
    // 后台线程调用；模板保留注释，事务串行读改写。返回 -1 现有内容无效、0 失败、1 无变化、2 已提交。
    // Call on a worker; comments survive serialized transactions. Returns -1 for invalid existing content, 0 failure, 1 unchanged, 2 committed.
    // update 为空时以模板原子恢复默认；提交失败仍保留原文件。事务句柄仅在回调内有效。
    // A null update atomically restores the template, retaining the old file on commit failure. Transaction handles live only during the callback.
    int (*ini_update)(const char* mod_id, const char* relative, const char* template_utf8, uint32_t template_bytes, CrimsonIniUpdateFn update, void* context);
    int (*memory_is_readable)(const void* address, size_t bytes);
    int (*memory_is_executable)(const void* address);
    // 后台线程读取日志尾部；名称为空表示当前会话。最大 8 MiB，不创建日志；返回 1 成功、2 代次无变化、-1 容量不足、0 失败。
    // Read logs on a worker; an empty name selects the current session. At most 8 MiB, without creating logs; returns 1, 2 unchanged, -1 for small buffers, or 0 on failure.
    // out_revision 输入 UINT64_MAX 强制读取；当前会话代次相同时不访问磁盘。out_bytes 不包含结尾零。
    // Pass UINT64_MAX in out_revision to force a read; unchanged current sessions avoid disk access. out_bytes excludes NUL.
    int (*read_mod_log)(const char* mod_id, const char* file_name_utf8, uint32_t max_tail_bytes, char* output, uint32_t capacity, uint32_t* out_bytes, uint64_t* out_revision);
    // 只枚举指定模组的日志，最新文件优先；回调在调用线程执行，文件名仅在回调期间有效。
    // Enumerate only this mod's logs, newest first; callbacks run on the caller and filenames live only during each callback.
    int (*visit_mod_logs)(const char* mod_id, CrimsonModLogVisitFn visitor, void* context);
    // 读取物理输入，绕过菜单自身屏蔽；调用方负责前台与菜单状态门控，不产生输入事件。
    // Read physical input past menu suppression; callers gate foreground and menu state. These functions do not generate input events.
    int (*read_key_down)(uint32_t virtual_key);
    // 控制器索引为 0 至 3；返回 1 已连接、0 不可用，buttons 不含扳机，reserved 必须为零。
    // Controller indices are 0 through 3; returns 1 connected or 0 unavailable. Buttons exclude triggers and reserved must be zero.
    int (*read_gamepad)(uint32_t controller_index, CrimsonGamepadState* state);
    int (*memory_query)(const void* address, CrimsonMemoryRegion* region);
    // 安全读取当前进程内存，只有全部字节复制成功才返回 1，不改变页面权限。
    // Read this process safely, returning 1 only for a complete copy without changing page permissions.
    int (*memory_read)(const void* source, void* destination, size_t bytes);
    // 安装现有线程消息或低级输入 Hook；回调使用 Windows HOOKPROC 签名，线程范围由调用方指定。
    // Install thread message or low-level input hooks using a Windows HOOKPROC callback and caller-specified thread scope.
    void* (*windows_hook_install)(const char* mod_id, int32_t hook_id, void* callback, uint32_t thread_id);
    // 失败保留句柄及模块引用；成功后须排空自身回调再注销模组，注销前保留回调模块引用。
    // Failure retains ownership; after success drain callbacks before unregistering the mod, which releases retired callback module references.
    int (*windows_hook_remove)(const char* mod_id, void* handle);
    int (*scan_imports)(const char* module_name, CrimsonImportVisitFn visitor, void* context);
    // 为模块附近预留 Hook 跳板空间；同一映像重复调用不会重复占用，失败不改变现有 Hook。
    // Reserve nearby hook trampoline space once per image; failure does not change existing hooks.
    int (*prepare_hook_memory)(const char* module_name);
    // 返回本次运行选择的宿主后端；启动前或释放后返回 UNKNOWN，可从任意线程查询。
    // Return the host backend selected for this run, or UNKNOWN before selection and after release. Callable on any thread.
    CrimsonOverlayBackend (*get_overlay_backend)(void);
    // 第三层页面最多显示八个模组提示，按发布顺序排列，宿主的返回提示固定在最后。
    // A third-level page shows up to eight mod hints in published order, followed by the native Back guide.
    CrimsonModMenuSetKeyHintsFn set_mod_key_hints;
    int (*set_item_function_icon)(const char* mod_id, const char* tab_key, const char* item_key, CrimsonFunctionIcon icon);
    // 保存失败时，在 on_save_config 返回前从同一线程传入注册时的 user_data。其他调用会被忽略。
    // On save failure, pass the registration's user_data on the same thread before on_save_config returns. Other calls are ignored.
    void (*report_save_failure)(void* user_data);
    // 查询宿主是否正在捕获游戏输入，包括轮盘和弹窗。
    // Query whether the host is capturing game input, including the wheel and dialogs.
    int (*is_input_captured)(void);
    // owner 为零时申请新注册；更新时传入原句柄。返回零表示失败。
    // Pass zero to create a registration or its existing owner handle to update it. Zero is failure.
    uint64_t (*register_mod_owned)(const CrimsonModRegistration* reg, uint64_t owner);
    int (*unregister_mod_owned)(const char* mod_id, uint64_t owner);
    int (*open_custom_page_owned)(const char* mod_id, const char* page_id, const CrimsonCustomPageOptions* options,
                                  const CrimsonCallbackLifetime* lifetime);
    // 已弃用：保留可调用的空实现，返回零。
    // Deprecated. This callable compatibility stub returns zero.
    CRIMSON_RETIRED_DRAW("Use set_draw_layer")
    int (*set_overlay_layer_owned)(const char* mod_id, const char* layer_id, const CrimsonOverlayLayer* layer,
                                   const CrimsonCallbackLifetime* lifetime);
    // 启用：按表长度与非空指针检查各绘制能力。
    // Active. Check table size and pointer availability for each drawing operation.
    int (*submit_draw_commands)(const CrimsonDrawCommand* commands, uint32_t count);
    uint32_t (*draw_editor)(CrimsonTextEditorHandle editor, float x, float y, float width, float height, const CrimsonTextEditorStyle* style);
    int (*get_font_info)(CrimsonFontInfo* info);
    int (*set_draw_layer)(const char* mod_id, const char* layer_id, const CrimsonDrawLayer* config);
    // 精确文字度量：用宿主排版结果报告宽、高与行数，可在绘制回调之外调用。
    // Exact text metrics from the host layout, reporting width, height and line count; callable outside a draw
    // callback.
    // utf8 与 wide 择一非空；max_width 与 max_height 组成排版盒，<=0 表示该方向不限；params 可为空。
    // Pass exactly one of utf8 and wide; max_width and max_height form the layout box with <=0 unbounded, and
    // params may be null.
    // out->struct_size 由调用方填写，宿主只写它覆盖的字段；返回 1 表示成功。
    // The caller fills out->struct_size and the host writes only the covered fields; 1 means success.
    int (*measure_text)(const char* utf8, const wchar_t* wide, const CrimsonDrawTextParams* params,
                        float max_width, float max_height, CrimsonTextMetrics* out);
    // 登记一张常驻图像，只在此处上传像素；返回非零标识，失败返回零。
    // Register a resident image; pixels are uploaded here and nowhere else. Returns a nonzero identity, zero on
    // failure.
    // 像素为预乘 BGRA8，stride 至少为 width*4，byte_count 覆盖全部行；宿主复制像素，返回后调用方可释放缓冲区。
    // The pixels are premultiplied BGRA8 with stride at least width*4 and byte_count covering every row; the host
    // copies them, so the caller may free its buffer when the call returns.
    // 标识在 destroy_image 之前一直有效并跨帧复用；同一张图应登记一次，而不是每帧重登。
    // The identity stays valid until destroy_image and is reused across frames; register a given image once rather
    // than every frame.
    // 与 CRIMSON_DRAW_BGRA 的区别：那条命令每帧重传像素，这条只在登记时上传一次。
    // The difference from CRIMSON_DRAW_BGRA: that command re-sends pixels every frame while this one uploads once.
    uint64_t (*create_image)(const uint8_t* pixels, uint32_t width, uint32_t height, uint32_t stride,
                             uint32_t byte_count);
    // 释放一张常驻图像；未知或已释放的标识被忽略。
    // Release a resident image; an unknown or already released identity is ignored.
    void (*destroy_image)(uint64_t image_id);
    // 输出色彩空间查询：追加在 v1 表尾，旧版较短函数表按 struct_size 继续可用。
    // Output color space query: appended to the v1 table tail; older shorter tables stay usable via struct_size.
    // 调用方先把 out_info->struct_size 填为 sizeof(CrimsonOutputColorInfo)；返回 1 表示已填充，0 表示参数无效。
    // The caller sets out_info->struct_size to sizeof(CrimsonOutputColorInfo) first; 1 means filled, 0 means invalid.
    // 可在绘制回调内外调用；hdr_mode 与 paper_white_nits 与每帧叠加上下文口径一致。
    // Callable inside or outside draw callbacks; hdr_mode and paper_white_nits follow the per-frame overlay context.
    int (*get_output_color_info)(CrimsonOutputColorInfo* out_info);
    // 帧号计数器：追加在 v1 表尾，旧版较短函数表按 struct_size 继续可用。
    // Frame counter: appended to the v1 table tail; older shorter tables stay usable via struct_size.
    // 每个通过窗口与代理过滤的实际呈现帧递增 1，单调递增且不随帧统计快照重置，供模组按帧号做时序。
    // Incremented once per presented frame that passes the window and proxy filters; monotonically increasing
    // and not reset with the frame-stats snapshot, so mods can time logic by frame number.
    // 可在任意线程调用；旧宿主没有该槽位时按 CRIMSON_API_HAS 判定为不可用。
    // Callable from any thread; on older hosts without the slot CRIMSON_API_HAS reports it unavailable.
    uint64_t (*get_frame_counter)(void);
    // 为指定页签绑定或解除自绘页面（options 为 NULL 恢复普通设置页签）；保留顶部页签栏切换，仅替换内容区。
    // Bind or unbind a custom canvas for a settings tab (pass NULL options to restore a standard tab); keeps top tabbar switching and replaces the content area.
    int (*set_tab_custom_page)(const char* mod_id, const char* tab_key, const CrimsonCustomPageOptions* options);
    // 声明模组从模组列表打开时直接进入第三层完全自绘页面（options 为 NULL 恢复默认两层结构）；Esc 或 B 直接返回模组列表。
    // Declare that opening the mod from the mod list enters a third-level custom page directly (pass NULL options to restore default two-level view); Esc or B returns to the mod list.
    int (*set_mod_custom_page)(const char* mod_id, const char* page_id, const CrimsonCustomPageOptions* options);
    // 在自绘页面或自绘行内按矩形绘制已注册的原生控件并接管交互，返回 CrimsonControlDrawState 位掩码。
    // Draw a registered native control inside a custom page or custom row rectangle with host-managed input, returning CrimsonControlDrawState flags.
    uint32_t (*draw_control)(const char* mod_id, const char* tab_key, const char* item_key,
                             float left, float top, float right, float bottom,
                             const CrimsonControlDrawOptions* options);
    // 设置或清除当前第三层/自绘页面中嵌入式控件的共享焦点（item_key 为 NULL 或空串清除焦点）。
    // Set or clear shared focus on an embedded control in the active custom page or row (pass NULL or empty item_key to clear).
    int (*focus_control)(const char* mod_id, const char* tab_key, const char* item_key);
    // 复制宿主当前原生主题调色板到 out_palette（调用方须先填写 struct_size）。
    // Copy the host's active native theme palette into out_palette (caller must set struct_size first).
    int (*get_theme_palette)(CrimsonThemePalette* out_palette);
    // 在自绘页面或自绘行内按矩形绘制原生按键提示图标或按键按钮，返回 CRIMSON_CONTROL_STATE_HOVERED / FOCUSED / ACTIVATED。
    // Draw a native keyguide icon or keyguide button inside a custom page or row rectangle, returning CRIMSON_CONTROL_STATE_HOVERED / FOCUSED / ACTIVATED.
    uint32_t (*draw_keyguide)(float left, float top, float right, float bottom,
                              const CrimsonKeyguideDrawOptions* options);
    // 绘制原生设置滚动条（13px 轨道 + noise_00 滑块），支持拖动、点击轨道与滚轮；变化时写入 out_new_offset 并返回 CHANGED。
    // Draw a native settings scrollbar (13px track + noise_00 thumb) with drag, track click, and wheel; writes out_new_offset and returns CHANGED on change.
    uint32_t (*draw_scrollbar)(float left, float top, float right, float bottom,
                               const CrimsonScrollbarDrawOptions* options, float* out_new_offset);
    // 绘制原生页签栏，支持点击页签与 PrevTab/NextTab 切换；变化时写入 out_new_index 并返回 CHANGED。
    // Draw a native tab bar supporting tab clicks and PrevTab/NextTab; writes out_new_index and returns CHANGED on change.
    uint32_t (*draw_tab_bar)(float left, float top, float right, float bottom,
                             const CrimsonTabBarDrawOptions* options, uint32_t* out_new_index);
    // 绘制原生分组标题行（L 形渐隐装饰线或可折叠标题行），返回 HOVERED / FOCUSED / ACTIVATED。
    // Draw a native section header row (L-shaped fade deco lines or collapsible header), returning HOVERED / FOCUSED / ACTIVATED.
    uint32_t (*draw_section_header)(float left, float top, float right, float bottom,
                                    const CrimsonSectionHeaderDrawOptions* options);
    // 绘制底板容器（用于自绘卡片或分组容器）。
    // Draw a background panel sheet (for custom cards or panel containers).
    int (*draw_panel_sheet)(float left, float top, float right, float bottom, float opacity);
    // 开启带裁切与自动滚轮/拖拽滚动条的滚动容器（与 end_scroll_area 配对使用，返回 1 表示成功入栈）。
    // Begin a clipped scroll container with scrollbar and auto-scroll-into-view (pair with end_scroll_area; returns 1 on push).
    int (*begin_scroll_area)(float left, float top, float right, float bottom,
                             const CrimsonScrollbarDrawOptions* options, float* out_new_offset);
    // 结束当前由 begin_scroll_area 开启的滚动容器裁切。
    // End the scroll container clip started by begin_scroll_area.
    void (*end_scroll_area)(void);
    // 原地更新已登记常驻图像的像素（要求宽高与 create_image 时一致，返回 1 表示成功，0 表示失败）。
    // Update a registered resident image's pixels in place (width and height must match create_image; returns 1 on success, 0 on failure).
    int (*update_image)(uint64_t image_id, const uint8_t* pixels, uint32_t width, uint32_t height,
                        uint32_t stride, uint32_t byte_count);
    // 查询当前生效的最小字体大小与游戏最小字体大小设置（调用方须先填写 struct_size；返回 1 表示已填充，0 表示参数无效）。
    // Query the active minimum font size and game minimum font size setting (caller must set struct_size first; returns 1 on success, 0 on invalid arguments).
    int (*get_font_size_info)(CrimsonFontSizeInfo* out_info);
} CrimsonModMenuApiV1;
#undef CRIMSON_RETIRED_DRAW

#define CRIMSON_MOD_MENU_API_V1_BASE_SIZE ((uint32_t)offsetof(CrimsonModMenuApiV1, set_tab_actions))
// 先检查成员边界再读指针，适用于版本 1 的较短函数表。
// Check the member boundary before reading its pointer, including shorter version 1 tables.
#define CRIMSON_API_HAS(api, member) ((api).struct_size >= offsetof(CrimsonModMenuApiV1, member) + sizeof((api).member) && (api).member != 0)

#ifdef __cplusplus
}
#endif
