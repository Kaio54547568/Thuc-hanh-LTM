/*
 * ai.h - Bộ máy AI cờ vua phía server
 *
 * Người phụ trách: Tạ Hoàng Việt
 * Chức năng: đánh giá thế cờ tĩnh (centipawn theo góc nhìn Trắng) và tìm nước đi tốt nhất
 *            bằng Negamax + cắt tỉa Alpha-Beta kèm tìm kiếm tĩnh Quiescence
 *            (phục vụ cả chế độ chơi với máy lẫn gợi ý Hint).
 * Ghi chú: thuần C11, chỉ phụ thuộc server/chess.h để unit test độc lập.
 */

#ifndef CHESS_AI_H
#define CHESS_AI_H

#include "chess.h"

/**
 * @brief Chuyển tên độ khó ("easy", "medium", "hard") thành độ sâu tìm kiếm tương ứng.
 * @param diff Chuỗi tên độ khó (NULL hoặc rỗng mặc định là "medium").
 * @return 1 (easy), 2 (medium), 3 (hard), hoặc 0 nếu chuỗi không hợp lệ.
 */
int ai_parse_difficulty(const char *diff);

/**
 * @brief Đánh giá lợi thế thế cờ hiện tại (đơn vị centipawn; >0 là Trắng ưu thế).
 * @param g Trạng thái bàn cờ cần đánh giá.
 * @return Điểm lợi thế tính bằng centipawn.
 */
int ai_eval(const Chess *g);

/**
 * @brief Tìm nước đi tốt nhất cho bên đang đến lượt ở độ sâu chỉ định.
 * @param g Trạng thái bàn cờ hiện tại.
 * @param depth Độ sâu tìm kiếm (giới hạn 1..4; vd 1=Easy, 2=Medium, 3=Hard).
 * @param out_uci Bộ đệm nhận nước đi UCI tốt nhất (ít nhất 6 byte).
 * @param out_eval_cp Con trỏ nhận điểm đánh giá theo góc nhìn Trắng (có thể NULL).
 * @return 1 nếu tìm được nước đi hợp lệ, 0 nếu không còn nước đi.
 */
int ai_best_move(const Chess *g, int depth, char out_uci[6], int *out_eval_cp);

#endif
