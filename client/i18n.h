// i18n.h: the on-screen text of VI:MP, in Chinese.
//
// Everything the client draws goes through kit::text() and kit::measure() (ui_kit.h), so one lookup there
// translates the whole interface: the player list, the name tags, the badge, the notices, the settings menu.
// A string that is not in the table is returned unchanged, which is what player names, chat lines and the
// server's own text want.
//
// Text with any non-ASCII byte is drawn with the Chinese face instead of Barlow Condensed (ui_kit.h).
#pragma once

#include <string>
#include <unordered_map>

namespace i18n {

inline bool needsCjk(const std::string& s) {
    for (unsigned char c : s)
        if (c >= 0x80) return true;
    return false;
}

inline const std::string& tr(const std::string& s) {
    static const std::unordered_map<std::string, std::string> m = {
        // ---- player list, badge, notices ------------------------------------------------------------
        {"PLAYERS", "玩家"},
        {"Nobody near yet", "附近还没人"},
        {"AND %zu MORE", "还有 %zu 人"},
        {"↑ MORE", "↑ 更多"},
        {"↓ MORE", "↓ 更多"},
        {"is near", "靠近了"},
        {"left", "离开了"},
        {"down", "倒地"},
        {"shooting", "射击"},
        {"aiming", "瞄准"},
        {"driving", "驾驶"},
        {"passenger", "副驾"},
        {"armed", "持械"},
        {"you", "你"},

        // the same words once ui_kit has upper()ed them
        {"YOU", "你"},
        {"DOWN", "倒地"},
        {"SHOOTING", "射击"},
        {"AIMING", "瞄准"},
        {"DRIVING", "驾驶"},
        {"PASSENGER", "副驾"},
        {"ARMED", "持械"},
        {"CONNECTING", "连接中"},
        {"CONNECTED", "已连接"},
        {"DISCONNECTED", "已断开"},

        // ---- connecting -------------------------------------------------------------------------------
        {"REFUSED", "已拒绝"},
        {"PROGRESS", "进度"},
        {"RESOURCES", "资源"},
        {"STATUS", "状态"},
        {"Chat look", "聊天样式"},
        {"New: plates, wrapped lines, times and commands. Classic: as before.", "新版显示底板、自动换行、时间和命令。经典版沿用原来的样式。"},
        {"New", "新版"},
        {"Classic", "经典版"},
        {"COPIED", "已复制"},
        {"LINE COPIED", "已复制整行"},
        {"PASTED", "已粘贴"},
        {"CUT", "已剪切"},
        {"CONNECTION REFUSED", "连接被拒绝"},
        {"The server refused the connection", "服务器拒绝了连接"},
        {"Connecting to ", "正在连接 "},
        {"Sending handshake...", "正在握手…"},
        {"FETCHING SERVER", "获取服务器信息"},
        {"Contacting the server and waiting for a slot...", "正在联系服务器，等待空位…"},
        {"DOWNLOADING RESOURCES", "下载资源"},
        {"LOADING RESOURCES", "加载资源"},
        {"STARTING RESOURCES", "启动资源"},
        {"Requesting resources...", "正在请求资源…"},
        {"ENTERING WORLD", "进入世界"},
        {"Almost there...", "马上就好…"},
        {"Loading map and assets...", "正在加载地图与资源…"},
        {"Handshake complete", "握手完成"},
        {"Connected to ", "已连接 "},
        {"Lost the connection to the server", "与服务器的连接已断开"},
        {"Disconnected: the server stopped answering", "已断开：服务器无响应"},
        {"Waiting for the server…", "正在等待服务器…"},
        {"Waiting…", "等待中…"},
        {"No answer from ", "无响应："},
        {"CONNECTION LOST", "连接已断开"},
        {"The game closes", "游戏将关闭"},
        {"Refused: ", "被拒绝："},
        {"Refused by ", "被拒绝："},
        {"Disconnected from ", "已断开："},
        {"SESSION LOG", "会话日志"},

        // ---- chat and voice ---------------------------------------------------------------------------
        {"ENTER SEND · ESC CLOSE", "Enter 发送 · Esc 关闭"},
        {"PUSH N TO TALK", "按住 N 说话"},
        {"PUSH ", "按住 "},
        {" TO TALK", " 说话"},
        {"OPEN MIC", "常开麦克风"},
        {"HEARD BY 2", "2 人能听到"},
        {"HEARD BY ", "能听到："},
        {"NOBODY IN RANGE HEARS YOU", "范围内没人听得到"},
        {"THE MICROPHONE HEARS NOTHING", "麦克风没有声音"},
        {"NO MICROPHONE", "没有麦克风"},
        {"NO REPLY FROM THE SERVER", "服务器无回应"},
        {"SENDING", "发送中"},
        {"SENDING TO THE SERVER", "正在发送"},
        {"NOT CONNECTED", "未连接"},
        {"THE SERVER MUTED YOU", "服务器已静音你"},
        {"MUTED BY A SCRIPT", "被脚本静音"},
        {"YOU HEAR YOURSELF (SETTINGS)", "能听到自己（设置）"},

        // ---- settings menu: voice ---------------------------------------------------------------------
        {"Microphone and speakers", "麦克风与扬声器"},
        {"Windows default", "Windows 默认"},
        {"Default: ", "默认："},
        {"Not connected", "未连接"},
        {"Where your voice comes from. Default follows Windows.", "语音来源。默认跟随 Windows。"},
        {"Speakers or headphones", "扬声器或耳机"},
        {"Where the others' voices play. Default follows Windows.", "其他人的声音从哪播放。默认跟随 Windows。"},
        {"Microphone level", "麦克风电平"},
        {"Speak: the bar moves. The tick is where the open microphone starts.",
         "说话：进度条会动。刻度线是常开麦克风的起音点。"},
        {"Hear yourself", "听到自己"},
        {"Test the speakers", "测试扬声器"},
        {"Plays two notes where the voices play.", "在语音输出的位置播放两个音。"},
        {"Voice chat", "语音聊天"},
        {"Off: you neither hear nor are heard.", "关闭：听不到别人，别人也听不到你。"},
        {"Push to talk", "按键说话"},
        {"Open microphone", "常开麦克风"},
        {"Push to talk: hold ", "按键说话：按住 "},
        {"Voice volume", "语音音量"},
        {"How loud the others are.", "其他人的音量。"},
        {"Microphone gain", "麦克风增益"},
        {"How loud you are to the others.", "你对其他人的音量。"},
        {"not in vimp.ini", "不在 vimp.ini 里"},
        {"CAPS LOCK", "大写锁定"},
        {"LEFT ALT", "左 Alt"},

        // ---- settings menu: players and world ----------------------------------------------------------
        {"Players and world", "玩家与世界"},
        {"Player blips", "玩家标记"},
        {"A blip on every other player's copy (minimap and map).", "在其他玩家的替身上显示标记（小地图和大地图）。"},
        {"Players only", "仅玩家"},
        {"None of the game's own people or traffic.", "没有游戏自带的路人和车辆。"},
        {"Empty world", "空世界"},
        {"No people, traffic or parked cars over the whole map (with players_only=1).",
         "整张地图没有路人、车流和路边停车（需 players_only=1）。"},
        {"Interpolation", "插值"},
        {"Hermite", "Hermite 曲线"},
        {"Linear", "直线"},
        {"Hermite: copies move on a curve between poses. Linear: straight lines.",
         "Hermite：替身在两个位置间沿曲线移动。Linear：走直线。"},
        {"Adaptive delay", "自适应延迟"},
        {"Each player shown as far behind as their poses need.", "每个玩家按其位置更新需要显示在相应延迟之后。"},

        // ---- settings menu: combat --------------------------------------------------------------------
        {"Combat", "战斗"},
        {"Damage by me", "我的伤害"},
        {"Which drops of a copy's health are ours.", "哪些掉血算作我方造成。"},
        {"Damage sync", "伤害同步"},
        {"Health a copy loses to us goes to its player.", "替身被我们打掉的血同步给本人。"},
        {"Melee sync", "近战同步"},
        {"Another player's punches played with the game's fighting.", "用游戏自带的格斗动作播放其他玩家的出拳。"},
        {"Melee blame", "近战归因"},
        {"A copy in reach that loses health while you fight: your blow.", "你打斗时身边的替身掉血，判定为你出拳。"},
        {"Melee react", "近战反应"},
        {"A blow taken is felt: a cry and a small push.", "被打会有反应：喊叫并轻微后退。"},
        {"Hurt apply", "受伤应用"},
        {"Copy hit guard", "替身受击保护"},
        {"Health a copy's own blows or car take from you is given back.", "替身自己出拳或开车对你造成的伤害会还回去。"},
        {"Shot sync", "射击同步"},
        {"Other players' shots fire a harmless bullet from their copy.", "其他玩家开枪时从其替身射出一发无伤害子弹。"},
        {"Drive-by shots", "车载射击"},
        {"Shots from a car are shown too.", "从车里开的枪也会显示。"},
        {"Aim sync", "瞄准同步"},
        {"A copy raises its weapon while its player aims.", "本人瞄准时替身举起武器。"},
        {"Shot task", "射击动作"},
        {"An aiming copy fires with the weapon task (animation, flash).", "瞄准的替身用武器动作开火（动作、枪口火光）。"},
        {"Death sync", "死亡同步"},
        {"A player's death kills their copy here.", "玩家死亡时其替身也在此处倒地。"},
        {"Weapon give", "武器同步"},
        {"The weapon another player holds is given to their copy.", "把其他玩家手持的武器给其替身。"},
        {"Weapon give, second way", "武器同步（备用方式）"},
        {"When the inventory refuses a weapon, it is given another way.", "背包拒绝该武器时换一种方式给予。"},
        {"Weapon drops", "武器掉落"},
        {"Dropped weapons lie on the ground for everyone.", "掉落的武器对所有人可见并可拾取。"},
        {"Drop on death", "死亡掉落"},
        {"When you die, the weapon you held is dropped.", "死亡时掉落手持武器。"},
        {"Drop key", "丢弃键"},
        {"Lets the weapon in hand go.", "丢掉手持武器。"},
        {"Pick up key", "拾取键"},
        {"Picks up a weapon on the ground near you.", "拾起附近地上的武器。"},
        {"Passenger key", "副驾键"},
        {"Gets you into the nearest car's free passenger seat.", "进入最近车辆的副驾驶空位。"},

        // ---- settings menu: vehicles ------------------------------------------------------------------
        {"Vehicles", "载具"},
        {"Siren and police parts", "警笛与警用配件"},
        {"Send the siren and fit police parts on copies.", "同步警笛并为替身装上警用配件。"},
        {"Vehicle damage", "车辆损伤"},
        {"Doors, tyres, windows, body and engine health.", "车门、轮胎、车窗、车身和引擎耐久。"},
        {"Burnouts", "烧胎"},
        {"Burnouts shown on copies.", "替身上显示烧胎。"},

        // ---- settings menu: outfits -------------------------------------------------------------------
        {"Outfits", "外观"},
        {"Outfit mode", "外观模式"},
        {"How copies are dressed; changing it dresses them again.", "替身如何穿戴；改动后会重新穿戴。"},
        {"Outfit sync", "外观同步"},
        {"What you wear is sent; copies are dressed.", "同步你的穿着；替身会穿上同样的衣服。"},
        {"Outfit body", "外观身体"},
        {"A copy's own body goes in first.", "先把替身自己的身体放进去。"},
        {"Outfit allowed bodies", "外观允许的身体"},
        {"Items' bodies put on the game's allowed list.", "把物品对应的身体加入游戏允许列表。"},

        // ---- settings menu: interface -----------------------------------------------------------------
        {"Interface", "界面"},
        {"Debug panel", "调试面板"},
        {"The network and sync panel, top left, and the world marks.", "左上角的网络与同步面板，以及世界标记。"},
        {"Name tags", "名字牌"},
        {"Names, health and state over other players.", "在其他玩家头上显示名字、血量和状态。"},
        {"Name tag distance", "名字牌距离"},
        {"Players further away get no tag.", "更远的玩家不显示名字牌。"},
        {"Name tag timing", "名字牌时序"},
        {"Player list", "玩家列表"},
        {"Top right; its key shows and hides it.", "右上角；按键显示或隐藏。"},
        {"Notices", "提示"},
        {"When the link drops or comes back, and for /car and drops.", "连接断开或恢复时，以及 /car 和掉落物。"},
        {"Text chat", "文字聊天"},
        {"Off: no chat lines and Enter does nothing.", "关闭：不显示聊天，Enter 无效。"},
        {"Game phone off", "关闭游戏手机"},
        {"No police, the server's spawn point (vimp play sets it).", "没有警察，使用服务器出生点（由 vimp play 设置）。"},
        {"Interface size", "界面大小"},
        {"Everything VI:MP draws, bigger or smaller.", "VI:MP 绘制的一切，放大或缩小。"},

        // ---- settings menu: connection ----------------------------------------------------------------
        {"Connection", "连接"},
        {"Connection lost after", "断开判定"},
        {"Silence from the server before the box shows.", "服务器静默多久后弹出提示框。"},
        {"How long the box counts down before we disconnect.", "提示框倒计时多久后断开。"},
        {"Close the game", "关闭游戏"},
        {"When the countdown ends, the game closes.", "倒计时结束时关闭游戏。"},

        // ---- settings menu: diagnostics ---------------------------------------------------------------
        {"Diagnostics", "诊断"},
        {"Prompt log", "提示日志"},
        {"In vimp.log, why each resource prompt is drawn or not.", "在 vimp.log 里记录每条资源提示为何显示或隐藏。"},
        {"DEBUG · TESTS", "调试 · 测试"},
        {"TAB DEBUG · TESTS", "TAB 调试 · 测试"},
        {"Saved: restart the game", "已保存：重启游戏生效"},
        {"Updated from vimp.ini", "已从 vimp.ini 更新"},
        {"updated from the launcher", "已从启动器更新"},

        // ---- game prompts -----------------------------------------------------------------------------
        {"Examinar  E", "查看  E"},

        // ---- settings menu: group headings (ui_kit upper()s them) --------------------------------------
        {"INTERFACE", "界面"},
        {"VOICE", "语音"},
        {"COMBAT", "战斗"},
        {"VEHICLES", "载具"},
        {"OUTFITS", "外观"},
        {"CONNECTION", "连接"},
        {"DIAGNOSTICS", "诊断"},
        {"PLAYERS AND WORLD", "玩家与世界"},
        {"MICROPHONE AND SPEAKERS", "麦克风与扬声器"},

        // ---- settings menu: values and buttons ---------------------------------------------------------
        {"ON", "开"},
        {"OFF", "关"},
        {"ON ", "开 "},
        {"PLAY", "播放"},
        {"Play", "播放"},
        {"Talk", "说话方式"},
        {"Microphone", "麦克风"},
        {"(restart)", "（需重启）"},
        {"Never", "从不"},
        {"None", "无"},
        {"none", "无"},
        {"On", "开"},
        {"Off", "关"},

        // ---- settings menu: footer ---------------------------------------------------------------------
        {"↑↓ CHOOSE · ←→ CHANGE · ESC CLOSE", "↑↓ 选择 · ←→ 修改 · Esc 关闭"},

        // ---- settings menu: row descriptions that were still English ------------------------------------
        {"On: the game's phone does not open (INPUT_PHONE disabled, and the T key kept from the game).",
         "开：游戏内手机不会打开（禁用 INPUT_PHONE，并拦截游戏里的 T 键）。"},
        {"Off: as in the game.", "关：和游戏里一样。"},
        {"Turn the camera: if the tags trail their players, raise it; if they run ahead, lower it.",
         "转动视角：如果名字牌落后于玩家，就调高；跑在前面就调低。"},
        {"Your microphone in your headphones, as the others hear it. Only you; off when the menu closes.",
         "把你自己麦克风的声音放到耳机里，效果和别人听到的一样。只影响你；关闭菜单时自动关掉。"},
        {"Push to talk: hold the key. Open: whenever the microphone hears you.",
         "按键说话：按住按键。常开：麦克风一有声音就发。"},
        {"Microsoft YaHei", "微软雅黑"},
        {"(read when the game starts)", "（游戏启动时读取）"},
        {"(restart)", "（需重启）"},
    };
    auto it = m.find(s);
    return it == m.end() ? s : it->second;
}

}  // namespace i18n
