/*
 * client/i18n.h - Quản lý đa ngôn ngữ song ngữ Việt / Anh cho client GTK 4
 *
 * Người phụ trách: Nguyễn Sĩ Lộc
 * Mục đích:
 *   - Hỗ trợ chuyển đổi trực tiếp Tiếng Việt (mặc định) và English trên giao diện GTK 4.
 * Nguyên tắc thiết kế:
 *   - Chỉ dịch chuỗi hiển thị phía UI; giữ nguyên toàn bộ bản tin JSON giao thức
 *     để đảm bảo tương thích hoàn toàn với server và bộ kiểm thử tự động.
 */

#ifndef CHESS_CLIENT_I18N_H
#define CHESS_CLIENT_I18N_H

#include <gtk/gtk.h>

/* Mã ngôn ngữ giao diện đang hỗ trợ. */
typedef enum {
    LANG_VI = 0, /* Tiếng Việt (mặc định) */
    LANG_EN = 1  /* Tiếng Anh */
} UiLang;

/* Danh sách khóa văn bản giao diện ánh xạ sang bảng từ điển DICT trong i18n.c. */

typedef enum {
    T_WIN_TITLE = 0,
    T_HEADER_TITLE,
    T_TAB_ARENA,
    T_TAB_PROFILE,
    T_TAB_TOURNEY,
    T_LANG_BTN,
    T_OFFLINE,
    T_RTT_UNKNOWN,
    T_STATUS_NOT_CONNECTED,
    T_ACCOUNT_TAG,
    T_GUEST_TAG,

    T_LBL_IPV4,
    T_LBL_PORT,
    T_LBL_USER,
    T_PH_PASSWORD,
    T_BTN_LOGIN,
    T_BTN_REGISTER,
    T_BTN_GUEST,
    T_BTN_RESUME,
    T_BTN_DISCONNECT,
    T_ERR_PORT,
    T_ERR_NO_TOKEN,
    T_ERR_NAME,
    T_ERR_PASSWORD,
    T_DLG_LOGIN_TITLE,
    T_DLG_REGISTER_TITLE,
    T_LBL_USERNAME,
    T_LBL_PASSWORD,
    T_LBL_CONFIRM_PW,
    T_BTN_CREATE_ACC,
    T_ERR_PW_SHORT,
    T_ERR_PW_MISMATCH,
    T_ST_CONNECTING,
    T_ST_DISCONNECTING,
    T_ST_CONN_FAILED,
    T_ST_DISCONNECTED,
    T_ST_AUTH_OK,
    T_ST_GUEST_OK,
    T_ST_NEED_CONNECT,
    T_ST_QUEUE_FULL,

    T_INFO_INITIAL,
    T_CLOCK_OPP_UNTIMED,
    T_CLOCK_YOU_UNTIMED,
    T_UNTIMED,
    T_SIDE_WHITE,
    T_SIDE_BLACK,
    T_YOU,
    T_TAG_CHECK,
    T_TAG_PAUSED,
    T_ST_BOARD_CONFIRMED,
    T_ST_PAUSED_WAIT,
    T_ST_WAIT_OPP,
    T_ST_PICK_PIECE,
    T_ST_MOVE_SENT,
    T_LBL_PROMOTE,
    T_PROMO_Q,
    T_PROMO_R,
    T_PROMO_B,
    T_PROMO_N,
    T_BTN_RESIGN,
    T_BTN_DRAW,
    T_BTN_PAUSE,
    T_BTN_RESUME_GAME,
    T_BTN_REMATCH,
    T_BTN_HINT,
    T_BTN_PGN,
    T_BTN_ACCEPT,
    T_BTN_DECLINE,
    T_DLG_RESIGN_TITLE,
    T_DLG_RESIGN_MSG,
    T_BTN_CANCEL,
    T_DLG_PGN_TITLE,
    T_BTN_COPY_PGN,
    T_BTN_CLOSE,
    T_ST_PGN_COPIED,
    T_HDR_MOVES,
    T_HDR_MATCH_CHAT,
    T_PH_CHAT,
    T_BTN_SEND,
    T_OFFER_DRAW,
    T_OFFER_PAUSE,
    T_OFFER_REMATCH,
    T_ST_DRAW_DECLINED,
    T_ST_PAUSE_DECLINED,
    T_ST_REMATCH_CLOSED,
    T_ST_HINT_FMT,
    T_ST_GAME_OVER,
    T_GAME_FINISHED,
    T_RESULT_WORD,
    T_BOARD_INFO_FMT,
    T_EVAL_MATE_FMT,
    T_EVAL_NUM_FMT,

    T_HDR_ONLINE,
    T_PH_TARGET,
    T_LBL_CLOCK,
    T_TC_10_0,
    T_TC_20_0,
    T_TC_30_0,
    T_PH_FEN,
    T_BTN_CHALLENGE,
    T_BTN_FIND_MATCH,
    T_BTN_CANCEL_MATCH,
    T_ST_SEARCHING,
    T_ST_MATCH_CANCELLED,
    T_ST_CHALLENGE_SENT,
    T_NO_INVITE,
    T_PENDING_INVITES_FMT,
    T_HDR_AI,
    T_AI_EASY,
    T_AI_MEDIUM,
    T_AI_HARD,
    T_AI_WHITE,
    T_AI_BLACK,
    T_AI_RANDOM,
    T_BTN_PLAY_AI,

    T_HDR_PROFILE,
    T_PH_PROF_USER,
    T_BTN_LOOKUP,
    T_PROF_EMPTY,
    T_CHART_EMPTY,
    T_HDR_LEADERBOARD,
    T_BTN_REFRESH_TOP,
    T_HDR_HISTORY,
    T_PH_HIST_USER,
    T_BTN_LOAD_HIST,
    T_PAGE_FMT,
    T_REP_EMPTY,
    T_REP_START_FMT,
    T_REP_PLY_FMT,
    T_BTN_PLAY,
    T_BTN_PAUSE_REP,
    T_BTN_EXPORT_PGN,
    T_PROF_SUM_FMT,

    T_HDR_SPECTATOR,
    T_BTN_REFRESH_ROOMS,
    T_BTN_LEAVE_WATCH,
    T_WATCH_SELECT,
    T_WATCH_LEFT,
    T_WATCH_START_FMT,
    T_WATCH_END_FMT,
    T_WATCH_LIVE_FMT,
    T_ROOM_LINE_FMT,
    T_PH_SPEC_CHAT,
    T_HDR_TOURNEY,
    T_T_SIZE_4,
    T_T_SIZE_8,
    T_BTN_FILL_AI,
    T_BTN_CREATE,
    T_BTN_LIST,
    T_BTN_JOIN,
    T_BTN_LEAVE,
    T_BTN_START,
    T_T_NONE_SELECTED,
    T_ST_SELECT_TOURNEY,
    T_T_CUP_FMT,
    T_T_WINNER_PREFIX,
    T_T_PARTICIPANTS,
    T_T_BRACKET,

    T_KEY_COUNT
} TextKey;

/**
 * @brief Khởi tạo ngôn ngữ theo biến môi trường CHESS_LANG (mặc định Tiếng Việt).
 */
void i18n_init(void);

/**
 * @brief Lấy mã ngôn ngữ đang kích hoạt.
 * @return LANG_VI hoặc LANG_EN.
 */
UiLang i18n_get_lang(void);

/**
 * @brief Chuyển đổi qua lại giữa Tiếng Việt và Tiếng Anh.
 */
void i18n_toggle_lang(void);

/**
 * @brief Tra chuỗi giao diện theo khóa và ngôn ngữ hiện tại.
 * @param key Khóa văn bản trong enum TextKey.
 * @return Con trỏ chuỗi UTF-8 tĩnh (rỗng nếu khóa không hợp lệ).
 */
const char *tr(TextKey key);

/**
 * @brief Dịch chuỗi màu quân hoặc lượt đi từ giao thức ("white"/"black").
 * @param side Chuỗi phe nhận từ server.
 * @return Chuỗi hiển thị đã dịch (hoặc chuỗi gốc nếu không khớp).
 */
const char *i18n_side(const char *side);

/**
 * @brief Dịch lý do kết thúc ván từ server ("checkmate", "timeout", ...).
 * @param reason Mã lý do kết thúc ván.
 * @return Chuỗi hiển thị đã dịch theo ngôn ngữ hiện tại.
 */
const char *i18n_reason(const char *reason);

/**
 * @brief Dịch trạng thái người chơi trong bản tin LOBBY ("idle", "playing", ...).
 * @param status Chuỗi trạng thái từ server.
 * @return Chuỗi hiển thị đã dịch theo ngôn ngữ hiện tại.
 */
const char *i18n_lobby_status(const char *status);

/**
 * @brief Dịch chế độ chơi ("pvp", "vs_ai", "custom", "tournament").
 * @param mode Mã chế độ chơi từ giao thức.
 * @return Chuỗi hiển thị đã dịch theo ngôn ngữ hiện tại.
 */
const char *i18n_mode(const char *mode);

/**
 * @brief Dịch trạng thái giải đấu hoặc cặp đấu ("waiting", "running", "finished").
 * @param status Mã trạng thái giải đấu.
 * @return Chuỗi hiển thị đã dịch theo ngôn ngữ hiện tại.
 */
const char *i18n_tourney_status(const char *status);

/**
 * @brief Dịch lý do đóng lời mời ("declined", "expired", ...).
 * @param reason Mã lý do đóng lời mời.
 * @return Chuỗi hiển thị đã dịch theo ngôn ngữ hiện tại.
 */
const char *i18n_invite_close_reason(const char *reason);

/**
 * @brief Định dạng mã lỗi từ server sang thông báo thân thiện theo ngôn ngữ hiện tại.
 * @param code Mã lỗi giao thức (vd "AUTH_FAILED", "NAME_TAKEN").
 * @param detail Mô tả gốc từ server (dùng khi ở tiếng Anh hoặc mã chưa ánh xạ).
 * @return Chuỗi thông báo phù hợp để hiện lên thanh trạng thái.
 */
const char *i18n_error_detail(const char *code, const char *detail);

/**
 * @brief Cập nhật danh sách chuỗi cho GtkDropDown và giữ nguyên chỉ số đang chọn.
 * @param dropdown Widget GtkDropDown cần cập nhật.
 * @param items Mảng chuỗi kết thúc bằng NULL.
 */
void i18n_dropdown_set_strings(GtkWidget *dropdown, const char *const *items);

/**
 * @brief Tạo danh sách chọn thời gian mỗi bên, mặc định 10 phút ("10+0").
 * @return Con trỏ widget GtkDropDown mới tạo.
 */
GtkWidget *i18n_time_control_dropdown(void);

/**
 * @brief Cập nhật nhãn thời gian trong dropdown sau khi đổi ngôn ngữ.
 * @param dropdown Widget GtkDropDown thời gian.
 */
void i18n_time_control_apply_lang(GtkWidget *dropdown);

/**
 * @brief Lấy giá trị giao thức time_control tương ứng với mục đang chọn.
 * @param dropdown Widget GtkDropDown thời gian.
 * @return Chuỗi giá trị gửi server (vd "10+0", "20+0", "30+0").
 */
const char *i18n_time_control_selected(GtkWidget *dropdown);

#endif
