/*
 * chess.h - Bộ máy kiểm tra luật cờ vua thuần C11
 *
 * Người phụ trách: Tạ Hoàng Việt
 * Chức năng: biểu diễn trạng thái bàn cờ 64 ô, kiểm tra nước đi hợp lệ,
 *            nhập thành, bắt tốt qua đường, phong cấp, chiếu/chiếu hết,
 *            các quy tắc hòa (stalemate, 50 nước, thiếu lực lượng) và FEN.
 * Ghi chú: module không phụ thuộc socket, GTK hay SQLite để unit test độc lập.
 */

#ifndef CHESS_RULES_H
#define CHESS_RULES_H

/* Quy ước bàn cờ: board[0] = a8 ... board[63] = h1; chữ HOA = Trắng, chữ thường = Đen, '.' = trống. */
typedef struct {
    char board[64];     /* Trạng thái 64 ô bàn cờ */
    int turn;           /* Lượt đi hiện tại: 0 = Trắng, 1 = Đen */
    unsigned castling;  /* Bitmask quyền nhập thành: WK=1, WQ=2, BK=4, BQ=8 */
    int ep;             /* Chỉ số ô bắt tốt qua đường (0..63), hoặc -1 nếu không có */
    int halfmove;       /* Số nửa nước từ lần ăn quân hoặc đi tốt gần nhất (luật 50 nước) */
    int fullmove;       /* Số lượt đầy đủ, bắt đầu từ 1 và tăng sau nước của Đen */
} Chess;

/**
 * @brief Khởi tạo bàn cờ ở trạng thái xuất phát chuẩn.
 * @param g Con trỏ trạng thái bàn cờ cần khởi tạo.
 */
void chess_init(Chess *g);

/**
 * @brief Chuyển ký hiệu ô đại số (vd "e2") thành chỉ số mảng 0..63.
 * @param s Chuỗi tọa độ có ít nhất 2 ký tự ('a'..'h', '1'..'8').
 * @return Chỉ số 0..63 nếu hợp lệ, -1 nếu sai định dạng.
 */
int chess_square(const char *s);

/**
 * @brief Kiểm tra Vua của một bên có đang bị chiếu hay không.
 * @param g Trạng thái bàn cờ.
 * @param side Bên cần kiểm tra (0 = Trắng, 1 = Đen).
 * @return 1 nếu đang bị chiếu (hoặc không tìm thấy Vua), 0 nếu an toàn.
 */
int chess_in_check(const Chess *g, int side);

/**
 * @brief Thực hiện và kiểm tra nước đi UCI (gồm an toàn Vua, nhập thành, bắt tốt qua đường, phong cấp).
 * @param g Trạng thái bàn cờ (chỉ thay đổi khi nước đi hợp lệ).
 * @param uci Chuỗi nước đi UCI (vd "e2e4", "e1g1", "e7e8q").
 * @param error Bộ đệm ghi lý do lỗi (có thể NULL).
 * @param error_size Kích thước bộ đệm error.
 * @return 1 nếu nước đi hợp lệ và đã áp dụng, 0 nếu bất hợp lệ.
 */
int chess_move(Chess *g, const char *uci, char *error, unsigned error_size);

/**
 * @brief Kiểm tra bên đến lượt còn ít nhất một nước đi hợp lệ nào không.
 * @param g Trạng thái bàn cờ.
 * @return 1 nếu còn nước hợp lệ, 0 nếu hết nước (chiếu hết hoặc hòa pat/stalemate).
 */
int chess_has_moves(const Chess *g);

/**
 * @brief Liệt kê các nước đi hợp lệ của bên đến lượt dưới dạng UCI.
 * @param g Trạng thái bàn cờ.
 * @param out Mảng chuỗi UCI đầu ra (mỗi phần tử ít nhất 6 byte).
 * @param max_moves Số nước tối đa có thể ghi vào out.
 * @return Tổng số nước đi hợp lệ tìm được.
 */
int chess_legal_moves(const Chess *g, char out[][6], int max_moves);

/**
 * @brief Chuyển một nước đi UCI hợp lệ thành ký hiệu đại số chuẩn SAN (vd "Nf3", "O-O", "exd6", "e8=Q#").
 * @param before Trạng thái bàn cờ trước khi đi nước này.
 * @param uci Chuỗi nước đi UCI cần chuyển.
 * @param out Bộ đệm nhận chuỗi SAN (ít nhất 16 byte).
 * @return 1 nếu nước đi hợp lệ và sinh SAN thành công, 0 nếu nước đi bất hợp lệ.
 */
int chess_move_san(const Chess *before, const char *uci, char out[16]);

/**
 * @brief Xuất trạng thái bàn cờ đầy đủ ra chuỗi FEN (6 trường).
 * @param g Trạng thái bàn cờ.
 * @param out Bộ đệm kết quả có kích thước ít nhất 128 byte.
 */
void chess_fen(const Chess *g, char out[128]);

/**
 * @brief Tạo khóa vị trí (4 trường đầu FEN) để phát hiện hòa lặp lại 3 lần.
 * @param g Trạng thái bàn cờ.
 * @param out Bộ đệm kết quả có kích thước ít nhất 96 byte.
 */
void chess_position_key(const Chess *g, char out[96]);

/**
 * @brief Nạp và kiểm tra tính hợp lệ của một chuỗi FEN bất kỳ (thiết lập thế cờ tùy biến).
 * @param g Con trỏ trạng thái bàn cờ đầu ra (chỉ ghi đè khi FEN hợp lệ).
 * @param fen Chuỗi FEN 6 trường (hoặc 4 trường tối thiểu, mặc định halfmove=0, fullmove=1).
 * @param error Bộ đệm ghi chi tiết lỗi (có thể NULL).
 * @param error_size Kích thước bộ đệm error.
 * @return 1 nếu nạp thành công, 0 nếu FEN sai định dạng hoặc phi logic.
 */
int chess_from_fen(Chess *g, const char *fen, char *error, unsigned error_size);

/**
 * @brief Kiểm tra điều kiện hòa theo luật 50 nước (100 nửa nước không ăn quân/đi tốt).
 * @param g Trạng thái bàn cờ.
 * @return 1 nếu đủ điều kiện hòa 50 nước, 0 nếu chưa.
 */
int chess_is_fifty_move_draw(const Chess *g);

/**
 * @brief Kiểm tra điều kiện hòa do hai bên không đủ lực lượng chiếu hết.
 * @param g Trạng thái bàn cờ.
 * @return 1 nếu thiếu lực lượng (K vs K, K+N vs K, hoặc chỉ còn Vua + các Tượng cùng màu ô), 0 nếu đủ.
 */
int chess_is_insufficient_material(const Chess *g);

/**
 * @brief Kiem tra phe 'side' (0=Trang, 1=Den) co kha nang chieu het doi phuong khong (FIDE 6.9 khi doi thu het gio).
 * @return 0 neu phe 'side' chi con Vua don doc hoac toan ban thieu luc luong; 1 neu co the chieu het.
 */
int chess_side_can_mate(const Chess *g, int side);

#endif
