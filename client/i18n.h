/*
 * client/i18n.h - Quan ly da ngon ngu (Tieng Viet mac dinh / English) cho GTK 4 client
 *
 * Nguyen tac: chi dich chuoi hien thi phia UI; giu nguyen toan bo ban tin JSON giao thuc
 *             de dam bao tuong thich hoan toan voi server va bo kiem thu tu dong.
 */

#ifndef CHESS_CLIENT_I18N_H
#define CHESS_CLIENT_I18N_H

#include <gtk/gtk.h>

typedef enum {
    LANG_VI = 0,
    LANG_EN = 1
} UiLang;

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
 * @brief Khoi tao ngon ngu theo bien moi truong CHESS_LANG (mac dinh Tieng Viet).
 */
void i18n_init(void);

/**
 * @brief Lay ngon ngu dang kich hoat.
 * @return LANG_VI hoac LANG_EN.
 */
UiLang i18n_get_lang(void);

/**
 * @brief Chuyen doi qua lai giua Tieng Viet va Tieng Anh.
 */
void i18n_toggle_lang(void);

/**
 * @brief Tra chuoi giao dien theo khoa va ngon ngu hien tai.
 * @param key Khoa van ban.
 * @return Con tro chuoi UTF-8 tinh.
 */
const char *tr(TextKey key);

/**
 * @brief Dich chuoi mau quan / luot di tu giao thuc ("white"/"black").
 */
const char *i18n_side(const char *side);

/**
 * @brief Dich ly do ket thuc van tu server ("checkmate", "timeout", ...).
 */
const char *i18n_reason(const char *reason);

/**
 * @brief Dich trang thai nguoi choi trong LOBBY ("idle", "playing", ...).
 */
const char *i18n_lobby_status(const char *status);

/**
 * @brief Dich che do choi ("pvp", "vs_ai", "custom", "tournament").
 */
const char *i18n_mode(const char *mode);

/**
 * @brief Dich trang thai giai dau / cap dau ("waiting", "running", "finished").
 */
const char *i18n_tourney_status(const char *status);

/**
 * @brief Dich ly do dong loi moi ("declined", "expired", ...).
 */
const char *i18n_invite_close_reason(const char *reason);

/**
 * @brief Dinh dang ma loi tu server sang thong bao than thien theo ngon ngu hien tai.
 */
const char *i18n_error_detail(const char *code, const char *detail);

/**
 * @brief Cap nhat danh sach chuoi cho GtkDropDown va giu nguyen muc dang chon.
 * @param dropdown Widget GtkDropDown.
 * @param items Mang chuoi ket thuc bang NULL.
 */
void i18n_dropdown_set_strings(GtkWidget *dropdown, const char *const *items);

/** @brief Tao danh sach thoi gian moi ben, mac dinh 10 phut. */
GtkWidget *i18n_time_control_dropdown(void);

/** @brief Cap nhat nhan thoi gian sau khi doi ngon ngu. */
void i18n_time_control_apply_lang(GtkWidget *dropdown);

/** @brief Lay gia tri time_control de gui server tu lua chon hien tai. */
const char *i18n_time_control_selected(GtkWidget *dropdown);

#endif
