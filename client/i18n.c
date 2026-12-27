/*
 * client/i18n.c - Bảng từ điển song ngữ Tiếng Việt (mặc định) / English cho client GTK 4
 *
 * Người phụ trách: Nguyễn Sĩ Lộc
 * Mục đích:
 *   - Lưu trữ toàn bộ cặp chuỗi Việt/Anh phục vụ giao diện GTK 4.
 *   - Cung cấp các hàm tra cứu và ánh xạ mã giao thức (phe, lý do kết thúc, lỗi, thời gian)
 *     sang ngôn ngữ hiển thị tương ứng mà không làm thay đổi định dạng bản tin JSON.
 */

#include "i18n.h"
#include <stdlib.h>
#include <string.h>

static UiLang current_lang = LANG_VI; /* Ngôn ngữ hiện hành của giao diện */

/* Cặp chuỗi dịch tương ứng giữa Tiếng Việt và Tiếng Anh cho một khóa TextKey. */
typedef struct {
    const char *vi; /* Chuỗi Tiếng Việt */
    const char *en; /* Chuỗi Tiếng Anh */
} LangPair;

/* Bảng từ điển tĩnh ánh xạ theo chỉ số enum TextKey. */

static const LangPair DICT[T_KEY_COUNT] = {
    [T_WIN_TITLE]            = {"Cờ Vua Mạng · v1.0", "Chess Network Lab · v1.0"},
    [T_HEADER_TITLE]         = {"CỜ VUA MẠNG / NETWORK LAB", "CHESS / NETWORK LAB"},
    [T_TAB_ARENA]            = {"Sàn Đấu", "Play Arena"},
    [T_TAB_PROFILE]          = {"Hồ Sơ & Xem Lại", "Profile & Replay"},
    [T_TAB_TOURNEY]          = {"Xem Live & Giải Đấu", "Watch & Tourney"},
    [T_LANG_BTN]             = {"VI → EN", "EN → VI"},
    [T_OFFLINE]              = {"Ngoại tuyến", "Offline"},
    [T_RTT_UNKNOWN]          = {"Độ trễ: -- ms", "RTT: -- ms"},
    [T_STATUS_NOT_CONNECTED] = {"Chưa kết nối", "Not connected"},
    [T_ACCOUNT_TAG]          = {"Tài khoản", "Account"},
    [T_GUEST_TAG]            = {"Khách", "Guest"},

    [T_LBL_IPV4]             = {"IPv4", "IPv4"},
    [T_LBL_PORT]             = {"Cổng", "Port"},
    [T_LBL_USER]             = {"Tên", "User"},
    [T_PH_PASSWORD]          = {"Mật khẩu", "Password"},
    [T_BTN_LOGIN]            = {"Đăng nhập", "Login"},
    [T_BTN_REGISTER]         = {"Đăng ký", "Register"},
    [T_BTN_GUEST]            = {"Vào Khách", "Connect as guest"},
    [T_BTN_RESUME]           = {"Khôi phục", "Resume"},
    [T_BTN_DISCONNECT]       = {"Ngắt kết nối", "Disconnect"},
    [T_ERR_PORT]             = {"Cổng phải nằm trong khoảng 1–65535.", "Port must be 1-65535."},
    [T_ERR_NO_TOKEN]         = {"Chưa có phiên cũ để khôi phục.", "No saved session token to resume."},
    [T_ERR_NAME]             = {"Tên: 1–24 ký tự ASCII chữ, số hoặc '_'.", "Name: 1-24 ASCII letters/digits/_."},
    [T_ERR_PASSWORD]         = {"Nhập mật khẩu để đăng nhập hoặc đăng ký.", "Enter password to login or register."},
    [T_DLG_LOGIN_TITLE]      = {"Đăng nhập tài khoản", "Sign In"},
    [T_DLG_REGISTER_TITLE]   = {"Đăng ký tài khoản mới", "Create Account"},
    [T_LBL_USERNAME]         = {"Tên tài khoản (chữ/số/_):", "Username (letters/digits/_):"},
    [T_LBL_PASSWORD]         = {"Mật khẩu:", "Password:"},
    [T_LBL_CONFIRM_PW]       = {"Nhập lại mật khẩu:", "Confirm password:"},
    [T_BTN_CREATE_ACC]       = {"Tạo tài khoản", "Create Account"},
    [T_ERR_PW_SHORT]         = {"Mật khẩu đăng ký cần tối thiểu 6 ký tự.", "Password must be at least 6 characters."},
    [T_ERR_PW_MISMATCH]      = {"Mật khẩu nhập lại chưa khớp.", "Passwords do not match."},
    [T_ST_CONNECTING]        = {"Đang kết nối...", "Connecting..."},
    [T_ST_DISCONNECTING]     = {"Đang ngắt kết nối...", "Disconnecting..."},
    [T_ST_CONN_FAILED]       = {"Kết nối thất bại. Kiểm tra IPv4, cổng và server.", "Connection failed. Check host/IPv4, port and server."},
    [T_ST_DISCONNECTED]      = {"Đã ngắt kết nối khỏi server.", "Disconnected from server."},
    [T_ST_AUTH_OK]           = {"Đăng nhập thành công. Sẵn sàng thi đấu.", "Authenticated. Ready to play."},
    [T_ST_GUEST_OK]          = {"Đã vào sảnh với tư cách Khách. Hãy thách đấu đối thủ.", "Joined as guest. Challenge an available player."},
    [T_ST_NEED_CONNECT]      = {"Hãy kết nối vào server trước.", "Connect and join first."},
    [T_ST_QUEUE_FULL]        = {"Quá nhiều lệnh đang chờ gửi.", "Too many pending commands."},

    [T_INFO_INITIAL]         = {"Kết nối để thách đấu hoặc đấu với AI.", "Connect and challenge or play vs AI."},
    [T_CLOCK_OPP_UNTIMED]    = {"Đối thủ · Tự do", "Opponent · Untimed"},
    [T_CLOCK_YOU_UNTIMED]    = {"Bạn · Tự do", "You · Untimed"},
    [T_UNTIMED]              = {"Tự do", "Untimed"},
    [T_SIDE_WHITE]           = {"Trắng", "White"},
    [T_SIDE_BLACK]           = {"Đen", "Black"},
    [T_YOU]                  = {"Bạn", "You"},
    [T_TAG_CHECK]            = {" · CHIẾU TƯỚNG", " · CHECK"},
    [T_TAG_PAUSED]           = {" · TẠM DỪNG", " · PAUSED"},
    [T_ST_BOARD_CONFIRMED]   = {"Server đã xác nhận bàn cờ.", "Board confirmed by server."},
    [T_ST_PAUSED_WAIT]       = {"Ván đang tạm dừng. Bấm Tiếp tục trước.", "Game is paused. Click Resume first."},
    [T_ST_WAIT_OPP]          = {"Hãy chờ đến lượt của bạn.", "Wait for your opponent."},
    [T_ST_PICK_PIECE]        = {"Chọn một quân cờ của bạn trước.", "Select one of your pieces first."},
    [T_ST_MOVE_SENT]         = {"Đã gửi nước đi; chờ server xác nhận.", "Move sent; waiting for server validation."},
    [T_LBL_PROMOTE]          = {"Phong:", "Promote:"},
    [T_PROMO_Q]              = {"Hậu", "Queen"},
    [T_PROMO_R]              = {"Xe", "Rook"},
    [T_PROMO_B]              = {"Tượng", "Bishop"},
    [T_PROMO_N]              = {"Mã", "Knight"},
    [T_BTN_RESIGN]           = {"Đầu hàng", "Resign"},
    [T_BTN_DRAW]             = {"Hòa", "Draw"},
    [T_BTN_PAUSE]            = {"Tạm dừng", "Pause"},
    [T_BTN_RESUME_GAME]      = {"Tiếp tục", "Resume"},
    [T_BTN_REMATCH]          = {"Đấu lại", "Rematch"},
    [T_BTN_HINT]             = {"Gợi ý", "Hint"},
    [T_BTN_PGN]              = {"PGN", "PGN"},
    [T_BTN_ACCEPT]           = {"Chấp nhận", "Accept"},
    [T_BTN_DECLINE]          = {"Từ chối", "Decline"},
    [T_DLG_RESIGN_TITLE]     = {"Xác nhận đầu hàng", "Confirm resignation"},
    [T_DLG_RESIGN_MSG]       = {"Bạn muốn đầu hàng ván này?", "Resign this game?"},
    [T_BTN_CANCEL]           = {"Hủy", "Cancel"},
    [T_DLG_PGN_TITLE]        = {"Biên bản PGN", "Exported PGN"},
    [T_BTN_COPY_PGN]         = {"Sao chép PGN", "Copy PGN"},
    [T_BTN_CLOSE]            = {"Đóng", "Close"},
    [T_ST_PGN_COPIED]        = {"Đã sao chép PGN vào bộ nhớ tạm.", "PGN copied to clipboard."},
    [T_HDR_MOVES]            = {"NƯỚC ĐI", "MOVES"},
    [T_HDR_MATCH_CHAT]       = {"CHAT TRẬN ĐẤU", "MATCH CHAT"},
    [T_PH_CHAT]              = {"Nhắn đối thủ...", "Say glhf..."},
    [T_BTN_SEND]             = {"Gửi", "Send"},
    [T_OFFER_DRAW]           = {"%s đề nghị hòa.", "%s offers a draw."},
    [T_OFFER_PAUSE]          = {"%s xin tạm dừng ván đấu.", "%s requests a pause."},
    [T_OFFER_REMATCH]        = {"%s mời bạn đấu lại!", "%s invites you to a rematch!"},
    [T_ST_DRAW_DECLINED]     = {"Đối thủ từ chối hòa.", "Draw offer declined."},
    [T_ST_PAUSE_DECLINED]    = {"Đối thủ từ chối tạm dừng.", "Pause request declined."},
    [T_ST_REMATCH_CLOSED]    = {"Lời mời đấu lại đã đóng.", "Rematch offer closed."},
    [T_ST_HINT_FMT]          = {"Gợi ý: %s (ưu thế %+d cp)", "Hint: %s (eval %+d cp)"},
    [T_ST_GAME_OVER]         = {"Ván đã kết thúc. Có thể đấu lại hoặc thách đấu mới.", "Game finished. Rematch or challenge again."},
    [T_GAME_FINISHED]        = {"Ván đấu đã kết thúc", "Game finished"},
    [T_RESULT_WORD]          = {"Kết quả", "Result"},
    [T_BOARD_INFO_FMT]       = {"%s vs %s  [%s · %s]\nBạn: %s · Lượt: %s%s%s",
                                "%s vs %s  [%s · %s]\nYou: %s · Turn: %s%s%s"},
    [T_EVAL_MATE_FMT]        = {"Ưu thế: %sM", "Eval: %sM"},
    [T_EVAL_NUM_FMT]         = {"Ưu thế: %+.2f", "Eval: %+.2f"},

    [T_HDR_ONLINE]           = {"NGƯỜI CHƠI TRỰC TUYẾN", "ONLINE PLAYERS"},
    [T_PH_TARGET]            = {"Tên đối thủ (hoặc bấm danh sách)", "Opponent name (or click above)"},
    [T_LBL_CLOCK]            = {"Giờ mỗi bên:", "Time per player:"},
    [T_TC_10_0]              = {"10 phút", "10 min"},
    [T_TC_20_0]              = {"20 phút", "20 min"},
    [T_TC_30_0]              = {"30 phút", "30 min"},
    [T_PH_FEN]               = {"FEN thế cờ tùy chọn", "Optional custom FEN"},
    [T_BTN_CHALLENGE]        = {"Thách đấu", "Challenge"},
    [T_BTN_FIND_MATCH]       = {"Tìm trận", "Find Match"},
    [T_BTN_CANCEL_MATCH]     = {"Hủy tìm", "Cancel Match"},
    [T_ST_SEARCHING]         = {"Đang tìm đối thủ cùng mức Elo...", "Searching for Elo match..."},
    [T_ST_MATCH_CANCELLED]   = {"Đã hủy tìm trận.", "Matchmaking cancelled."},
    [T_ST_CHALLENGE_SENT]    = {"Đã gửi lời thách đấu. Chờ phản hồi (30s).", "Challenge sent. Waiting for acceptance (30s)."},
    [T_NO_INVITE]            = {"Chưa có lời mời", "No invitation"},
    [T_PENDING_INVITES_FMT]  = {"%d lời mời đang chờ — chọn để trả lời", "%d pending invite(s) — select & respond"},
    [T_HDR_AI]               = {"ĐẤU VỚI MÁY (AI)", "PLAY VS AI"},
    [T_AI_EASY]              = {"Dễ", "Easy"},
    [T_AI_MEDIUM]            = {"Vừa", "Medium"},
    [T_AI_HARD]              = {"Khó", "Hard"},
    [T_AI_WHITE]             = {"Trắng", "White"},
    [T_AI_BLACK]             = {"Đen", "Black"},
    [T_AI_RANDOM]            = {"Ngẫu nhiên", "Random"},
    [T_BTN_PLAY_AI]          = {"Đấu AI", "Play AI"},

    [T_HDR_PROFILE]          = {"HỒ SƠ KỲ THỦ & BIỂU ĐỒ ELO", "PLAYER PROFILE & ELO HISTORY"},
    [T_PH_PROF_USER]         = {"Tên tài khoản (trống = bạn)", "Username (empty = self)"},
    [T_BTN_LOOKUP]           = {"Tra cứu", "Lookup Profile"},
    [T_PROF_EMPTY]           = {"Thông tin tài khoản sẽ hiển thị tại đây.", "Account profile stats appear here."},
    [T_CHART_EMPTY]          = {"Chưa có biến động Elo (cần đấu xếp hạng tài khoản).", "No Elo history yet (play ranked account matches)."},
    [T_HDR_LEADERBOARD]      = {"BẢNG XẾP HẠNG ELO", "ELO LEADERBOARD"},
    [T_BTN_REFRESH_TOP]      = {"Làm mới Top", "Refresh Top"},
    [T_HDR_HISTORY]          = {"LỊCH SỬ VÁN ĐẤU & PHÁT LẠI", "MATCH HISTORY & REPLAY"},
    [T_PH_HIST_USER]         = {"Tên kỳ thủ", "Player history"},
    [T_BTN_LOAD_HIST]        = {"Tải lịch sử", "Load History"},
    [T_PAGE_FMT]             = {"Trang %d", "Page %d"},
    [T_REP_EMPTY]            = {"Chọn một ván trong Lịch sử để phát lại.", "Select a match from History to replay."},
    [T_REP_START_FMT]        = {"#%d: %s vs %s (%s · %s) · Thế ban đầu (0/%d)",
                                "#%d: %s vs %s (%s %s) · Start position (0/%d)"},
    [T_REP_PLY_FMT]          = {"#%d: %s vs %s · Nước %d/%d: %s (Ưu thế %+d cp)",
                                "#%d: %s vs %s · Ply %d/%d: %s (Eval %+d cp)"},
    [T_BTN_PLAY]             = {"Phát", "Play"},
    [T_BTN_PAUSE_REP]        = {"Tạm dừng", "Pause"},
    [T_BTN_EXPORT_PGN]       = {"Xuất PGN", "Export PGN"},
    [T_PROF_SUM_FMT]         = {"%s · Elo %d · Thắng/Thua/Hòa: %d / %d / %d",
                                "%s · Elo %d · W/L/D: %d / %d / %d"},

    [T_HDR_SPECTATOR]        = {"XEM TRỰC TIẾP QUA UDP", "LIVE UDP SPECTATOR"},
    [T_BTN_REFRESH_ROOMS]    = {"Làm mới phòng", "Refresh Rooms"},
    [T_BTN_LEAVE_WATCH]      = {"Rời xem", "Leave Watch"},
    [T_WATCH_SELECT]         = {"Chọn phòng đang đấu để xem trực tiếp qua UDP.", "Select a live room to watch over UDP."},
    [T_WATCH_LEFT]           = {"Đã rời phòng xem.", "Left spectator room."},
    [T_WATCH_START_FMT]      = {"Đang xem #%d: %s vs %s (UDP %d) · Lượt: %s",
                                "Watching #%d: %s vs %s (UDP port %d) · Turn: %s"},
    [T_WATCH_END_FMT]        = {"Đang xem #%d: %s vs %s · %s (%s)",
                                "Watching #%d: %s vs %s · %s (%s)"},
    [T_WATCH_LIVE_FMT]       = {"Xem #%d (UDP #%u): %s vs %s · Lượt: %s · Khán giả: %d · Ưu thế %+d",
                                "Watching #%d (UDP seq %u): %s vs %s · Turn: %s · Viewers: %d · Eval %+d"},
    [T_ROOM_LINE_FMT]        = {"#%d · %s vs %s · %s/%s · Nước %d · Người xem: %d",
                                "#%d · %s vs %s · %s/%s · Ply %d · Viewers: %d"},
    [T_PH_SPEC_CHAT]         = {"Chat khán giả...", "Spectator chat..."},
    [T_HDR_TOURNEY]          = {"GIẢI ĐẤU MINI KNOCKOUT", "MINI KNOCKOUT TOURNAMENTS"},
    [T_T_SIZE_4]             = {"4 Người", "4 Players"},
    [T_T_SIZE_8]             = {"8 Người", "8 Players"},
    [T_BTN_FILL_AI]          = {"Thêm AI", "Fill AI"},
    [T_BTN_CREATE]           = {"Tạo giải", "Create"},
    [T_BTN_LIST]             = {"Danh sách", "List"},
    [T_BTN_JOIN]             = {"Tham gia", "Join"},
    [T_BTN_LEAVE]            = {"Rời giải", "Leave"},
    [T_BTN_START]            = {"Bắt đầu", "Start"},
    [T_T_NONE_SELECTED]      = {"Chưa chọn giải đấu nào.", "No tournament selected."},
    [T_ST_SELECT_TOURNEY]    = {"Hãy chọn một giải đấu trước.", "Select a tournament first."},
    [T_T_CUP_FMT]            = {"Giải #%d: %s · %s · Vòng %d%s%s",
                                "Cup #%d: %s · %s · Round %d%s%s"},
    [T_T_WINNER_PREFIX]      = {" · Vô địch: ", " · Winner: "},
    [T_T_PARTICIPANTS]       = {"Danh sách kỳ thủ:\n", "Participants:\n"},
    [T_T_BRACKET]            = {"\nNhánh đấu loại trực tiếp:\n", "\nKnockout Bracket:\n"}
};

/**
 * @brief Khởi tạo ngôn ngữ giao diện dựa trên biến môi trường CHESS_LANG.
 */
void i18n_init(void) {
    const char *env = getenv("CHESS_LANG");
    if (env && (!strcmp(env, "en") || !strcmp(env, "EN"))) {
        current_lang = LANG_EN;
    } else {
        current_lang = LANG_VI;
    }
}

/**
 * @brief Lấy mã ngôn ngữ hiện đang sử dụng.
 * @return LANG_VI hoặc LANG_EN.
 */
UiLang i18n_get_lang(void) {
    return current_lang;
}

/**
 * @brief Đảo qua lại giữa chế độ Tiếng Việt và Tiếng Anh.
 */
void i18n_toggle_lang(void) {
    current_lang = (current_lang == LANG_VI) ? LANG_EN : LANG_VI;
}

/**
 * @brief Tra cứu chuỗi văn bản tĩnh theo khóa TextKey và ngôn ngữ hiện tại.
 * @param key Khóa văn bản cần tra.
 * @return Con trỏ chuỗi UTF-8 tĩnh, hoặc "" nếu khóa nằm ngoài phạm vi.
 */
const char *tr(TextKey key) {
    if (key < 0 || key >= T_KEY_COUNT) return "";
    return (current_lang == LANG_VI) ? DICT[key].vi : DICT[key].en;
}

/**
 * @brief Dịch mã phe ("white"/"black") nhận từ server sang tên hiển thị.
 * @param side Chuỗi phe trong bản tin JSON.
 * @return Tên phe đã dịch hoặc chuỗi gốc nếu không khớp.
 */
const char *i18n_side(const char *side) {
    if (!side || !*side) return "";
    if (!strcmp(side, "white")) return tr(T_SIDE_WHITE);
    if (!strcmp(side, "black")) return tr(T_SIDE_BLACK);
    return side;
}

/**
 * @brief Dịch lý do kết thúc ván cờ sang Tiếng Việt khi cần.
 * @param reason Mã lý do từ bản tin GAME_OVER.
 * @return Chuỗi mô tả đã dịch; giữ nguyên chuỗi gốc ở chế độ Tiếng Anh.
 */
const char *i18n_reason(const char *reason) {
    if (!reason || !*reason) return "";
    if (current_lang == LANG_EN) return reason;
    if (!strcmp(reason, "checkmate")) return "Chiếu hết";
    if (!strcmp(reason, "stalemate")) return "Hết nước đi";
    if (!strcmp(reason, "resign")) return "Đầu hàng";
    if (!strcmp(reason, "timeout")) return "Hết giờ";
    if (!strcmp(reason, "agree")) return "Thỏa thuận hòa";
    if (!strcmp(reason, "disconnect")) return "Mất kết nối";
    if (!strcmp(reason, "repetition")) return "Lặp lại 3 lần";
    if (!strcmp(reason, "fifty_move")) return "Luật 50 nước";
    if (!strcmp(reason, "insufficient")) return "Thiếu lực lượng";
    return reason;
}

/**
 * @brief Dịch trạng thái người chơi trong danh sách LOBBY.
 * @param status Mã trạng thái người chơi từ server.
 * @return Chuỗi hiển thị theo ngôn ngữ hiện tại.
 */
const char *i18n_lobby_status(const char *status) {
    if (!status || !*status) return "";
    if (current_lang == LANG_EN) return status;
    if (!strcmp(status, "ready")) return "Sẵn sàng";
    if (!strcmp(status, "idle")) return "Rảnh";
    if (!strcmp(status, "playing")) return "Đang đấu";
    if (!strcmp(status, "matching")) return "Tìm trận";
    if (!strcmp(status, "spectating")) return "Đang xem";
    if (!strcmp(status, "in_tournament")) return "Trong giải";
    return status;
}

/**
 * @brief Dịch mã chế độ ván đấu sang nhãn hiển thị.
 * @param mode Chuỗi chế độ ("pvp", "vs_ai", "custom", "tournament").
 * @return Nhãn chế độ theo ngôn ngữ hiện tại.
 */
const char *i18n_mode(const char *mode) {
    if (!mode || !*mode) return "";
    if (current_lang == LANG_EN) return mode;
    if (!strcmp(mode, "pvp")) return "PvP";
    if (!strcmp(mode, "vs_ai")) return "Đấu AI";
    if (!strcmp(mode, "custom")) return "Thế cờ";
    if (!strcmp(mode, "tournament")) return "Giải đấu";
    return mode;
}

/**
 * @brief Dịch trạng thái giải đấu hoặc cặp đấu loại trực tiếp.
 * @param status Mã trạng thái ("waiting", "running", "finished").
 * @return Chuỗi trạng thái đã dịch.
 */
const char *i18n_tourney_status(const char *status) {
    if (!status || !*status) return "";
    if (current_lang == LANG_EN) return status;
    if (!strcmp(status, "waiting")) return "Đang chờ";
    if (!strcmp(status, "running")) return "Đang diễn ra";
    if (!strcmp(status, "finished")) return "Kết thúc";
    return status;
}

/**
 * @brief Dịch lý do đóng lời mời thách đấu.
 * @param reason Mã lý do từ bản tin INVITE_CLOSED.
 * @return Chuỗi giải thích lý do đã dịch.
 */
const char *i18n_invite_close_reason(const char *reason) {
    if (!reason || !*reason) return "";
    if (current_lang == LANG_EN) return reason;
    if (!strcmp(reason, "declined")) return "Đối thủ đã từ chối";
    if (!strcmp(reason, "expired")) return "Lời mời đã hết hạn";
    if (!strcmp(reason, "cancelled")) return "Lời mời đã hủy";
    if (!strcmp(reason, "busy")) return "Đối thủ đang bận";
    if (!strcmp(reason, "offline")) return "Người mời đã thoát";
    return reason;
}

/**
 * @brief Ánh xạ mã lỗi giao thức sang thông báo Tiếng Việt thân thiện nếu có.
 * @param code Mã lỗi từ trường "code" của bản tin ERROR.
 * @param detail Chi tiết lỗi gốc từ server.
 * @return Thông báo đã dịch hoặc detail gốc khi ở Tiếng Anh / chưa có bản dịch.
 */
const char *i18n_error_detail(const char *code, const char *detail) {
    if (current_lang == LANG_EN || !code) return detail ? detail : "";
    if (!strcmp(code, "AUTH_FAILED")) return "Sai tên tài khoản hoặc mật khẩu.";
    if (!strcmp(code, "BAD_PASSWORD")) return "Mật khẩu phải từ 6 đến 128 ký tự.";
    if (!strcmp(code, "BAD_NAME")) return "Tên tài khoản không hợp lệ (1–24 ký tự ASCII chữ/số/_).";
    if (!strcmp(code, "NAME_TAKEN")) return "Tên tài khoản đã tồn tại hoặc đang được sử dụng.";
    if (!strcmp(code, "ALREADY_JOINED")) return "Tài khoản này hiện đang đăng nhập ở nơi khác.";
    if (!strcmp(code, "SESSION_EXPIRED")) return "Phiên đăng nhập cũ đã hết hạn.";
    return detail ? detail : "";
}

/**
 * @brief Thay thế mô hình chuỗi của GtkDropDown nhưng giữ lại chỉ số mục đang chọn.
 * @param dropdown Widget GtkDropDown cần cập nhật.
 * @param items Mảng chuỗi kết thúc bằng NULL.
 */
void i18n_dropdown_set_strings(GtkWidget *dropdown, const char *const *items) {
    if (!dropdown || !items) return;
    /* Lưu lại chỉ số hiện tại vì gtk_drop_down_set_model sẽ đặt lại mục chọn. */
    guint sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(dropdown));
    GtkStringList *list = gtk_string_list_new(items);
    gtk_drop_down_set_model(GTK_DROP_DOWN(dropdown), G_LIST_MODEL(list));
    g_object_unref(list);
    guint n = 0;
    while (items[n]) n++;
    if (n > 0) gtk_drop_down_set_selected(GTK_DROP_DOWN(dropdown), sel < n ? sel : 0);
}

/* Ánh xạ cố định giữa giá trị giao thức time_control và khóa nhãn hiển thị. */
static const struct {
    const char *value; /* Giá trị gửi server (vd "10+0") */
    TextKey label;     /* Khóa nhãn dịch trong DICT */
} time_controls[] = {{"10+0", T_TC_10_0}, {"20+0", T_TC_20_0}, {"30+0", T_TC_30_0}};

/**
 * @brief Tạo widget GtkDropDown chọn thời gian mỗi bên theo ngôn ngữ hiện tại.
 * @return Con trỏ widget GtkDropDown mới tạo.
 */
GtkWidget *i18n_time_control_dropdown(void) {
    GtkWidget *dropdown = gtk_drop_down_new(NULL, NULL);
    i18n_time_control_apply_lang(dropdown);
    return dropdown;
}

/**
 * @brief Cập nhật lại danh sách nhãn thời gian cho dropdown sau khi đổi ngôn ngữ.
 * @param dropdown Widget GtkDropDown thời gian.
 */
void i18n_time_control_apply_lang(GtkWidget *dropdown) {
    const char *labels[G_N_ELEMENTS(time_controls) + 1] = {NULL};
    for (guint i = 0; i < G_N_ELEMENTS(time_controls); i++) labels[i] = tr(time_controls[i].label);
    i18n_dropdown_set_strings(dropdown, labels);
}

/**
 * @brief Trả về giá trị time_control chuẩn giao thức của mục đang chọn.
 * @param dropdown Widget GtkDropDown thời gian.
 * @return Chuỗi giá trị thời gian (mặc định "10+0" nếu dropdown NULL hoặc vượt biên).
 */
const char *i18n_time_control_selected(GtkWidget *dropdown) {
    guint selected = dropdown ? gtk_drop_down_get_selected(GTK_DROP_DOWN(dropdown)) : 0;
    return time_controls[selected < G_N_ELEMENTS(time_controls) ? selected : 0].value;
}
