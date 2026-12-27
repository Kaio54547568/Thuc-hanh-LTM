/*
 * auth.h - Giao diện quản lý tài khoản, xác thực mật khẩu và phiên đăng nhập
 *
 * Người phụ trách: Đinh Ngọc Khánh
 * Mục đích module: khai báo API xử lý REGISTER, LOGIN, RESUME; cấp/quản lý
 *                  session_token cho cả tài khoản lẫn khách (guest) để khôi phục
 *                  vào ván đấu khi rớt mạng trong thời gian ân hạn (grace 15s).
 * Luồng xử lý chính: main loop định tuyến lệnh auth -> auth_handle() kiểm tra
 *                    chống chiếm tên & mật khẩu OpenSSL -> gắn SessionEntry vào slot.
 */

#ifndef CHESS_AUTH_H
#define CHESS_AUTH_H

#include "cJSON.h"

/**
 * @brief Kiểm tra tên lệnh JSON có thuộc nhóm xác thực (REGISTER, LOGIN, RESUME) không.
 * @param type Chuỗi loại bản tin cần kiểm tra.
 * @return 1 nếu thuộc nhóm auth, 0 nếu không.
 */
int auth_is_command(const char *type);

/**
 * @brief Xử lý các lệnh REGISTER, LOGIN, RESUME cho client tại slot i.
 * @param i Chỉ số client trong mảng clients[].
 * @param req Gói tin JSON yêu cầu.
 */
void auth_handle(int i, const cJSON *req);

/**
 * @brief Cấp phiên tạm (session_token 64 ký tự hex) cho khách khi đăng nhập bằng HELLO.
 * @param i Chỉ số client trong mảng clients[].
 * @param out_token Bộ đệm nhận chuỗi token hex (64 ký tự + ký tự kết thúc chuỗi).
 */
void auth_issue_guest_token(int i, char out_token[65]);

/**
 * @brief Cập nhật trạng thái phiên khi client i ngắt kết nối để giữ chỗ nối lại.
 * @param i Chỉ số client vừa ngắt kết nối.
 * @param room_idx Chỉ số phòng đang chơi (>= 0 nếu cần giữ chỗ reconnect, -1 nếu không).
 * @param game_id Mã định danh ván đấu (games.id) của phòng đang chờ reconnect.
 * @param side Phe của người chơi trong phòng (0 = Trắng, 1 = Đen).
 */
void auth_on_disconnect(int i, int room_idx, int game_id, int side);

/**
 * @brief Xóa liên kết phòng khỏi tất cả phiên khi ván đấu game_id đã kết thúc.
 * @param game_id Mã định danh ván đấu đã kết thúc.
 */
void auth_clear_room_sessions(int game_id);

/**
 * @brief Kiểm tra tên người chơi có đang giữ chỗ reconnect trong thời gian ân hạn (grace 15s) không.
 * @param name Tên người chơi cần kiểm tra.
 * @return 1 nếu tên đang trong cửa sổ grace của một phòng còn hoạt động, 0 nếu không.
 */
int auth_name_in_grace(const char *name);

/**
 * @brief Luu bien nhan lenh da commit (MOVE/RESIGN) theo phien + game_id + request_id
 *        de phat lai idempotent ngay ca sau khi RESUME hoac sau khi van ket thuc.
 */
void auth_record_receipt(int i, int game_id, const char *req_id, const char *type);

/**
 * @brief Kiem tra lenh (game_id, req_id, type) co khop bien nhan da commit trong phien hien tai khong.
 */
int auth_has_receipt(int i, int game_id, const char *req_id, const char *type);

#endif
