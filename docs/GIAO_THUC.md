# Giao thức v0.2 — hợp đồng SV04 và lobby UI03

## Transport

TCP IPv4. Một frame = `uint32` độ dài **network byte order (big endian)** + đúng số byte JSON UTF-8.
Độ dài không gồm 4 byte tiền tố; 1–16384 byte. Không gửi ký tự NUL hay xuống dòng ngoài payload.
Mỗi JSON phải là object. Sai framing/JSON đóng kết nối; sai nghiệp vụ trả ERROR.
Các Stream tách ranh giới thông điệp và giữ phần chưa đủ byte. Hàng đợi có giới hạn; slow client
làm tràn hàng đợi bị ngắt để không chặn toàn bộ server.

Client gửi `type` dạng chuỗi 1–32 byte và `request_id` dạng chuỗi 1–64 byte trong mọi request.
Server trả cùng ID trong phản hồi trực tiếp. ID thiếu/sai kiểu/quá dài không được echo trong ERROR.
Object có khóa trùng bị từ chối với BAD_REQUEST; trường bổ sung được bỏ qua, không dùng để xác định danh tính.
STATE là sự kiện broadcast nên cả hai client có thể thấy ID của người gửi MOVE, không dùng ID đó để nhận diện người chơi.
LOBBY chủ động/INVITE/INVITE_CLOSED/GAME_OVER không có request_id.
LIST chỉ trả LOBBY có cùng request_id cho người yêu cầu, không phát sang client khác.
Server chưa cache request_id: **không tự động retry MOVE/RESIGN** sau timeout.
ID chỉ dùng đối chiếu phản hồi trong một kết nối, không phải khóa chống thực thi lặp.
Client nên sinh ID mới cho mỗi lệnh. Sự kiện có thể xen giữa các phản hồi; không giả định
frame kế tiếp là phản hồi của request vừa gửi. Phiên bản hợp đồng này không thêm trường version bắt buộc trên wire.

## Bảng lệnh và phản hồi trực tiếp

Mọi lệnh hoạt động dưới đây cần HELLO thành công trước, ngoại trừ HELLO.
Tất cả phản hồi lỗi có `type: ERROR`, `code` ổn định và request_id hợp lệ của yêu cầu.
`detail` là mô tả tùy chọn cho người đọc; client xử lý nghiệp vụ bằng `code`.

| Lệnh | Trường bắt buộc ngoài type/request_id | Thành công | Sự kiện liên quan |
|---|---|---|---|
| HELLO | name: chuỗi ASCII 1–24 byte | WELCOME | LOBBY tới mọi guest |
| LIST | Không | LOBBY cùng ID, chỉ người yêu cầu | Không |
| PING | Không | PONG | Không |
| CHALLENGE | target: tên đối thủ, chuỗi 1–24 byte | CHALLENGE_SENT | INVITE tới đối thủ, LOBBY tới mọi guest |
| ACCEPT | Không | OK | STATE tới hai bên, LOBBY tới mọi guest |
| DECLINE | Không | OK | INVITE_CLOSED tới hai bên, LOBBY tới mọi guest |
| MOVE | room_id: số nguyên dương ≤ 2147483647; uci: chuỗi đúng định dạng | OK sau khi lưu thành công | STATE; nếu kết thúc thêm GAME_OVER và LOBBY |
| RESIGN | room_id như MOVE | OK sau khi lưu thành công | GAME_OVER, LOBBY |

ACCEPT/DECLINE không cần tên người gửi vì mỗi người chỉ có một lời mời đến đang chờ.
MOVE gửi ACK `OK` trước STATE. Không gửi OK nếu sai luật hoặc lưu dữ liệu thất bại.
Thông điệp kết quả do server phát, client không được gửi GAME_OVER để tự nhận thắng.

## Hợp đồng tài khoản để tích hợp LG02/LG03/SV05

SV04 chốt trước tên lệnh và cấu trúc; phần xác thực vẫn thuộc các đầu việc tài khoản.

| Lệnh | Request | Phản hồi khi triển khai tài khoản |
|---|---|---|
| REGISTER | type, request_id, username, password | REGISTERED cùng request_id; không tự đăng nhập |
| LOGIN | type, request_id, username, password | LOGGED_IN cùng request_id, username, elo (số nguyên hoặc null) |

username: chuỗi 1–24 byte, sẽ dùng quy tắc `[A-Za-z0-9_]` như tên guest.
password: chuỗi 1–128 byte. Mật khẩu chỉ nằm trong request, không echo ra phản hồi hoặc ghi log.
LOGIN sau này gắn tài khoản vào socket hiện tại, không tin trường tên/color trong MOVE.
Tên guest không được dùng làm bằng chứng xác thực tài khoản.

**Hành vi chạy được hiện tại:** REGISTER/LOGIN thiếu hoặc sai kiểu/độ dài username/password
trả BAD_FIELDS; đúng kiểu/độ dài trả NOT_IMPLEMENTED, kể cả trước HELLO.
Chưa tạo tài khoản, kiểm tra mật khẩu, phát REGISTERED/LOGGED_IN hay tính Elo.
Các mã lỗi dành cho tích hợp sau: USERNAME_TAKEN, INVALID_CREDENTIALS, ALREADY_LOGGED_IN.
Đây là mã dự kiến, chưa được server hiện tại phát. Chưa gửi mật khẩu trên Internet vì transport chưa có TLS.

## Client → server

```json
{"type":"HELLO","request_id":"1","name":"Loc"}
{"type":"LIST","request_id":"2"}
{"type":"CHALLENGE","request_id":"3","target":"Viet"}
{"type":"ACCEPT","request_id":"4"}
{"type":"DECLINE","request_id":"5"}
{"type":"MOVE","request_id":"6","room_id":1,"uci":"e2e4"}
{"type":"MOVE","request_id":"7","room_id":1,"uci":"e7e8q"}
{"type":"RESIGN","request_id":"8","room_id":1}
{"type":"PING","request_id":"9"}
```

- HELLO bắt buộc trước các lệnh khác; quá 15 giây chưa HELLO thì đóng kết nối.
- Tên guest: 1–24 ký tự ASCII `[A-Za-z0-9_]`, phân biệt hoa thường, không trùng người đang kết nối.
- CHALLENGE: đối thủ phải ready, khác bản thân, cả hai không có lời mời đang chờ. Hết hạn sau 30 giây.
- ACCEPT/DECLINE áp dụng cho lời mời duy nhất của người nhận. Người gửi cầm trắng, người nhận cầm đen.
- `room_id` là ID ván trong database, không phải chỉ số mảng phòng; phải khớp ván của socket hiện tại.
- UCI dùng chữ thường, ví dụ `g1f3`, `e1g1`, `e7e8q`; phong cấp bắt buộc thêm `q/r/b/n`.
- Người chơi được xác định từ socket, không tin tên/color mà client tự truyền.

## Server → client

```json
{"type":"WELCOME","request_id":"1"}
{"type":"LOBBY","players":[{"name":"Loc","status":"ready","online":true,"elo":null},{"name":"Viet","status":"playing","online":true,"elo":null}]}
{"type":"CHALLENGE_SENT","request_id":"3"}
{"type":"INVITE","from":"Loc","expires_in":30}
{"type":"INVITE_CLOSED","reason":"declined"}
{"type":"OK","request_id":"4"}
{"type":"PONG","request_id":"9"}
{"type":"OK","request_id":"6"}
{"type":"ERROR","request_id":"6","code":"ILLEGAL_MOVE","detail":"Move leaves king in check"}
```

LOBBY là **snapshot đầy đủ**: thay thế danh sách cũ, không nối thêm. Mỗi phần tử có:

| Trường | Kiểu / ý nghĩa |
|---|---|
| name | Tên duy nhất của người đang kết nối |
| online | true; người đã ngắt kết nối bị loại khỏi snapshot |
| status | ready = có thể mời; playing = đang chơi; online = đang chờ lời mời/phản hồi và tạm bận |
| elo | Số nguyên không âm khi có xếp hạng; null = chưa xếp hạng |

Guest hiện tại luôn có `elo: null`. GUI hiển thị `Elo: Unrated`, không thay null bằng 0 hay điểm giả.
GUI đã hỗ trợ hiển thị số Elo từ server để tích hợp với LG08 sau này, bao gồm giá trị 0.
Server phát lại snapshot khi vào/rời lobby, gửi/đóng/hết hạn lời mời, bắt đầu/kết thúc trận.
Client giữ tên đối thủ đang chọn khi danh sách cập nhật; chỉ cho thách đấu nếu cả mình và đối thủ
ready, khác bản thân, kết nối còn hoạt động và không trong trận. Server vẫn kiểm tra lại để xử lý tranh chấp thời điểm.

STATE có các trường:

| Trường | Ý nghĩa |
|---|---|
| type | `STATE` |
| room_id | ID ván SQLite |
| ply | Số nửa nước đã đi, bắt đầu 0 |
| white / black | Tên hai người |
| board | Đúng 64 ký tự, từ a8 đến h8, rồi a7… đến h1 |
| fen | FEN đầy đủ gồm lượt, nhập thành, en passant, halfmove, fullmove |
| turn | `white` hoặc `black` |
| check | Bên đến lượt có đang bị chiếu không |
| last_move | UCI của nước vừa đi, rỗng lúc bắt đầu |
| request_id | ID của MOVE/ACCEPT gây ra sự kiện |

`PNBRQK` là quân trắng, `pnbrqk` là quân đen, `.` là ô trống.
Khởi tạo bàn:

```text
rnbqkbnr
pppppppp
........
........
........
........
PPPPPPPP
RNBQKBNR
```

Server lưu thành công trước khi phát STATE. Không đổi bàn khi nhận ERROR.
Khi có nước kết thúc: STATE cuối → GAME_OVER → LOBBY. Client giữ bàn cuối nhưng khóa thao tác.

```json
{"type":"GAME_OVER","room_id":1,"result":"0-1","reason":"checkmate"}
```

`result`: `1-0`, `0-1`, `1/2-1/2`. `reason`: `checkmate`, `stalemate`, `resign`, `disconnect`.
Khi server dừng/khởi động lại, ván dang dở được lưu `aborted`; chưa có cơ chế resume/thông báo phục hồi.

## Mã lỗi đang hoạt động

| Code | Ý nghĩa |
|---|---|
| BAD_REQUEST | Object không hợp lệ hoặc khóa trùng |
| BAD_REQUEST_ID | Thiếu/sai kiểu/rỗng/quá 64 byte |
| BAD_TYPE | type thiếu/sai kiểu/rỗng/quá 32 byte |
| BAD_FIELDS | Sai trường của lệnh tài khoản hoặc sai định dạng UCI |
| UNKNOWN_COMMAND | Không có lệnh này trong bộ lệnh |
| NOT_IMPLEMENTED | REGISTER/LOGIN đã được dành tên nhưng chưa có backend tài khoản |
| ALREADY_JOINED | Socket đã HELLO thành công |
| BAD_NAME / NAME_TAKEN | Tên guest không hợp lệ / đang được dùng |
| HELLO_REQUIRED | Lệnh hoạt động yêu cầu tham gia trước |
| BUSY / TARGET_BUSY | Bản thân / đối thủ đang chơi hoặc có lời mời |
| BAD_TARGET | target sai kiểu/độ dài, không tồn tại hoặc là bản thân |
| NO_INVITE | Không có lời mời còn hiệu lực |
| SERVER_FULL | Không còn phòng trống |
| STORAGE_ERROR | Không lưu được dữ liệu; không áp dụng nước đi mới |
| NOT_IN_GAME | Người gửi không ở trong ván |
| BAD_ROOM | ID phòng sai kiểu, không phải số nguyên dương hợp lệ hoặc không khớp ván |
| NOT_YOUR_TURN | Chưa tới lượt người gửi |
| ILLEGAL_MOVE | UCI đúng cú pháp nhưng nước đi vi phạm luật; có thể kèm detail |

Thứ tự kiểm tra: object/khóa trùng → request_id → type → schema/tên lệnh →
HELLO/phiên → điều kiện nghiệp vụ → lưu dữ liệu → phản hồi/sự kiện.
ERROR nghiệp vụ không đóng kết nối. Frame/JSON sai đóng kết nối và không bảo đảm có ERROR.
Client phải hiển thị lỗi và cho người dùng tiếp tục thao tác phù hợp.

## Chưa có backend trong v0.2

REGISTER/LOGIN (chỉ có hợp đồng và lỗi NOT_IMPLEMENTED), tính Elo, MATCHMAKE,
PAUSE/RESUME, DRAW_OFFER/ACCEPT, REMATCH, HISTORY, REPLAY.
Các lệnh chưa được dành tên trả UNKNOWN_COMMAND. Không hiển thị chúng như tính năng đã hoạt động.
