# Quy tắc lập trình dự án Chess Network Lab (BTL Lập trình mạng)

Tài liệu này là quy chuẩn bắt buộc khi viết, sửa hoặc mở rộng mã nguồn trong dự án **Chess Network Lab**.
Mọi thay đổi phải giữ kiến trúc sạch, tối giản, bám sát hợp đồng giao thức tại `docs/GIAO_THUC.md` và ranh giới module tại `docs/KIEN_TRUC.md`.

---

## 1. Ranh giới giữa Code Mạng tự viết và Thư viện ngoài

Đây là bài tập lớn môn **Lập trình mạng**, vì vậy cần phân tách rõ phần lõi môn học với phần hỗ trợ:

### 1.1. Phần Lập trình mạng — BẮT BUỘC tự cài đặt (Không dùng framework event-loop/RPC cấp cao)
- Tự viết toàn bộ tầng socket và I/O cho luồng game chính bằng chuẩn POSIX Socket / Winsock (`<sys/socket.h>`, `<netinet/in.h>`, `<netinet/tcp.h>`, `<arpa/inet.h>`, `<netdb.h>`, `<poll.h>`, `<sys/select.h>`, `<fcntl.h>`, `WSAPoll()`):
  - `socket()`, `bind()`, `listen()`, `accept()`, `connect()`, `send()`, `recv()`, `sendto()`, `recvfrom()`, `setsockopt()`, `getsockopt()`, non-blocking I/O (`O_NONBLOCK`), `TCP_NODELAY`.
  - Framing bản tin TCP (tiền tố độ dài 4-byte `uint32` network byte order `htonl`/`ntohl`), xử lý chia/gộp dòng byte (`partial send/recv`) qua `Stream`.
  - Event loop trên server, hàng đợi gửi không chặn, timeout kết nối/lời mời, đo độ trễ (RTT), kênh **UDP** phát luồng xem trận cho khách vãng lai.
- **Cấm** dùng các framework trừu tượng hóa sẵn toàn bộ event loop/socket/RPC cho luồng game như `libuv`, `libevent`, `Boost.Asio`, `gRPC`, `libwebsockets`, `ZeroMQ`.

### 1.2. Thư viện ngoài `libc`, chuẩn C/POSIX & Mã nguồn mở ĐƯỢC PHÉP dùng
Để mã tự viết gọn nhẹ và tập trung vào phần lõi Lập trình mạng, dự án được phép dùng thêm các thư viện và header sau:
- **Thư viện ngoài `libc` (khai báo cờ liên kết trong `Makefile` khi sử dụng):**
  - **OpenSSL (`-lcrypto` / `libssl-dev`):** `<openssl/evp.h>`, `<openssl/sha.h>`, `<openssl/rand.h>`, `<openssl/err.h>` — hash mật khẩu (ưu tiên `EVP_*` / `PKCS5_PBKDF2_HMAC`), sinh token ngẫu nhiên (`RAND_bytes`), mã hóa AES-256-CBC.
  - **libcurl (`-lcurl` / `libcurl4-openssl-dev`):** `<curl/curl.h>` — được giảng viên cho phép dùng cho các tác vụ HTTP/HTTPS phụ trợ (vd tải tài nguyên, gọi API ngoài nếu có); **không** dùng thay cho kết nối TCP/UDP socket của ván cờ.
  - **POSIX Threads (`-pthread`):** `<pthread.h>` — tạo luồng (`pthread_create`, `pthread_detach`) và mutex (`pthread_mutex_*`) khi cần tách tác vụ nền (AI, UDP, stress-test).
  - **POSIX Resolver (`-lresolv`):** `<resolv.h>`, `<arpa/nameser.h>` — truy vấn/phân tích bản tin DNS khi cần; phân giải hostname thông thường ưu tiên `getaddrinfo()` (`<netdb.h>`).
  - **libxml2 (`-lxml2` / `libxml2-dev`):** `<libxml/HTMLparser.h>`, `<libxml/tree.h>`, `<libxml/uri.h>` — phân tích HTML/XML và chuẩn hóa URI nếu cần.
- **Thư viện chuẩn C11 & POSIX trong `libc`:** dùng đầy đủ các header chuẩn (`<stdio.h>`, `<stdlib.h>`, `<string.h>`, `<strings.h>`, `<ctype.h>`, `<regex.h>`, `<errno.h>`, `<stddef.h>`, `<stdint.h>`, `<stdbool.h>`, `<limits.h>`, `<inttypes.h>`, `<stdarg.h>`, `<unistd.h>`, `<sys/types.h>`, `<sys/stat.h>`, `<sys/wait.h>`, `<sys/time.h>`, `<signal.h>`, `<time.h>`). Nếu file dùng chung trên Windows thì bọc phần POSIX khác biệt tại `common/net.*`.
- **Thành phần ứng dụng ngoài môn học:**
  - **JSON:** `vendor/cJSON.c/.h` (đã có `v1.7.18`).
  - **Cơ sở dữ liệu:** `sqlite3` (hoặc `libpq` nếu chuyển PostgreSQL).
  - **Giao diện đồ họa (GUI):** `GTK 4`, bộ ảnh quân cờ SVG/PNG mã nguồn mở (CC0/MIT).
  - **Luật cờ nâng cao / AI Engine / FEN-PGN:** giữ `server/chess.*` tối giản hiện có hoặc tích hợp module C mã nguồn mở gọn nhẹ nếu cần.
- **Quy tắc đưa mã nguồn mở nhúng vào dự án:**
  1. Đặt mã nguồn nhúng vào `vendor/` kèm file giấy phép gốc (`<ten>.LICENSE`).
  2. Ghi rõ nguồn, phiên bản/tag và giấy phép trong `README.md`.
  3. Đảm bảo biên dịch được cả trên `Makefile` lẫn `scripts/build.py` (nếu hỗ trợ đa nền tảng).

---

## 2. Nguyên tắc Clean & Tối giản (Minimalist C)

1. **Giữ ranh giới module chặt chẽ:**
   - `common/net.*`: mọi khác biệt POSIX / Windows chỉ nằm tại đây.
   - `common/protocol.*`: chỉ đóng gói/giải gói frame và JSON; tuyệt đối không chứa logic cờ vua hay trạng thái phòng.
   - `server/main.c`: sở hữu `clients` và `rooms` trong 1 event loop duy nhất; không tạo nhiều luồng tranh chấp trạng thái dùng chung.
   - `server/match.c`: lớp điều phối giữa mạng, luật cờ, đồng hồ, AI và DB. Luôn thử thay đổi trên bản sao (`copy`), ghi DB thành công rồi mới cập nhật `Room` và gửi `STATE`.
   - `server/chess.*`, `server/ai.*`: thuần C chuẩn (`-std=c11`), không phụ thuộc socket, GTK hay SQLite để có thể unit test độc lập.
   - `client/`: luồng `network_worker` sở hữu socket; luồng GTK chỉ giao tiếp qua `GAsyncQueue` (`incoming`/`outgoing`), không tự phán quyết nước đi hợp lệ ở phía client.
2. **Viết hàm ngắn gọn, phẳng và rõ nghĩa:**
   - Mỗi hàm chỉ đảm nhận một trách nhiệm; ưu tiên **early return** khi kiểm tra lỗi để tránh lồng `if` sâu.
   - Không nhân bản code (DRY): hai đoạn xử lý giống nhau phải tách thành hàm helper dùng chung.
   - Không viết macro phức tạp hay trừu tượng hóa thừa; ưu tiên code thẳng, dễ đọc khi bảo vệ/vấn đáp.
3. **An toàn bộ nhớ & dữ liệu:**
   - Kiểm tra kích thước buffer, tràn hàng đợi, giá trị trả về của `malloc`/`calloc`, `recv`/`send`, `sqlite3_*` và luôn giải phóng tài nguyên (`cJSON_Delete`, `sqlite3_finalize`, `close`) trên mọi nhánh thoát.
   - Truy vấn DB bắt buộc dùng prepared statement (`sqlite3_prepare_v2` + `sqlite3_bind_*`), tuyệt đối không nối chuỗi SQL; các thao tác gắn liền nhau (lưu nước đi + cập nhật kết quả + cập nhật Elo) phải bọc trong transaction (`BEGIN ... COMMIT` / `ROLLBACK`).
4. **Chuẩn biên dịch:**
   - Mã C tự viết phải biên dịch sạch với `-std=c11 -O2 -Wall -Wextra -Wpedantic`, không để lại cảnh báo, biến thừa hay code chết.

---

## 3. Quy chuẩn Chú thích (Comment) theo mẫu `Code tham khảo`

Tham khảo phong cách trình bày rõ ràng, dễ giảng giải trong thư mục `Code tham khảo` (`TCP/tcp_server.c`, `UDP echo simple server/server.c`):

1. **Comment đầu file (`.h` và `.c`):** nêu tên file, mục đích module và luồng xử lý chính.
2. **Comment đầu hàm** (cho mọi hàm public trong `.h` và các hàm nghiệp vụ/mạng quan trọng): ghi rõ **Ý nghĩa**, **Đầu vào (`@param`)**, **Đầu ra (`@return`)**.
3. **Comment bên trong hàm & khai báo:**
   - Giải thích ngắn `#define` và các trường quan trọng trong `struct`.
   - Chia bước (`/* Buoc 1: ... */`, `/* Buoc 2: ... */`) tại các đoạn xử lý socket, framing, đồng bộ trận hoặc transaction DB.
   - Chú thích **lý do tại sao** (ví dụ: *vì sao TCP là dòng byte nên cần header độ dài*, *vì sao dùng `htons`/`htonl`*, *vì sao phải copy trạng thái trước khi commit DB*). Không comment thừa cho những dòng tự giải thích như `i++` hay `return 0;`.

### Mẫu chuẩn cần tuân theo:
```c
/*
 * udp_spectator.c - Kênh UDP phát trạng thái ván đấu cho khách vãng lai
 *
 * Chức năng: quản lý socket UDP non-blocking và gửi bản tin cập nhật bàn cờ
 *            tới danh sách khán giả đang theo dõi từng phòng.
 */

#define UDP_KEEPALIVE_SEC 15 /* Thời gian tối đa giữ khán giả nếu không có ping */

/**
 * @brief Tạo và bind socket UDP non-blocking cho server.
 *
 * Luồng xử lý:
 *   - Bước 1: Tạo socket AF_INET, SOCK_DGRAM.
 *   - Bước 2: Gán địa chỉ lắng nghe (htons/inet_pton) và gọi bind().
 *   - Bước 3: Chuyển socket sang chế độ non-blocking để dùng chung với poll().
 *
 * @param host Chuỗi địa chỉ IPv4 cần bind (vd "0.0.0.0").
 * @param port Cổng UDP cần mở.
 * @return socket_t hợp lệ nếu thành công, NET_INVALID nếu thất bại.
 */
socket_t udp_create_socket(const char *host, unsigned short port) {
    /* ... */
}
```

---

## 4. Quy tắc Đồng bộ & Kiểm thử trước khi hoàn thành

- Mọi thay đổi tên bản tin, trường JSON hay mã lỗi phải cập nhật đồng thời vào `docs/GIAO_THUC.md`, code và bộ test.
- Không tự ý sửa chữ ký hàm/struct dùng chung trong `server/app.h` mà không kiểm tra đủ cả phía server và client.
- Luôn giữ tính tương thích test: không chạy test ghi đè lên `chess.db` chính; test phải chạy độc lập trên DB tạm.
- Trước khi kết thúc mỗi phần việc, bắt buộc chạy kiểm tra biên dịch và test tương ứng:
  - `make all`
  - `make test` (hoặc `python3 scripts/build.py test`)
  - `make integration` (khi sửa luồng mạng/giao thức)
  - `make gui-test` (khi sửa giao diện GTK client)
