-- chess_dissector.lua - Wireshark Lua Dissector cho Chess Network Lab
--
-- Mục đích module:
--   Phân tích và hiển thị trực quan các bản tin nhị phân/JSON của dự án trong Wireshark.
--
-- Luồng xử lý chính:
--   1. Kênh TCP (cổng 5555): tách khung [4-byte uint32 big-endian][JSON UTF-8],
--      hỗ trợ TCP desegmentation cho cả trường hợp chia nhỏ (1 byte/lần) lẫn gộp gói (coalesced).
--   2. Kênh UDP (cổng 5556): nhận diện datagram có magic "CHESSUDP" (UDP_HELLO / UDP_STATE),
--      trích xuất room_id, seq, ply và kích thước datagram (<= 1400B để tránh phân mảnh IP).
--
-- Cài đặt: sao chép tệp này vào %APPDATA%\Wireshark\plugins\chess_dissector.lua
-- Display Filter gợi ý: chess_tcp || chess_udp
--
-- Người phụ trách: Nguyễn Sĩ Lộc (STT 17a Wireshark Lua Dissector & tiện ích bắt gói WSL).

-- Khai báo giao thức và các trường hiển thị cho kênh TCP (cổng 5555)
local chess_tcp = Proto("chess_tcp", "Chess Network Lab TCP Protocol")
local f_tcp_len   = ProtoField.uint32("chess_tcp.length", "Frame Length", base.DEC)
local f_tcp_type  = ProtoField.string("chess_tcp.type", "Message Type")
local f_tcp_reqid = ProtoField.string("chess_tcp.request_id", "Request ID")
local f_tcp_json  = ProtoField.string("chess_tcp.payload", "JSON Payload")
chess_tcp.fields = { f_tcp_len, f_tcp_type, f_tcp_reqid, f_tcp_json }

-- Khai báo giao thức và các trường nhận diện header logic cho kênh UDP Spectator (cổng 5556)
local chess_udp = Proto("chess_udp", "Chess Network Lab UDP Spectator Protocol")
local f_udp_magic = ProtoField.string("chess_udp.magic", "Magic")
local f_udp_type  = ProtoField.string("chess_udp.type", "Message Type")
local f_udp_room  = ProtoField.uint32("chess_udp.room_id", "Room ID", base.DEC)
local f_udp_seq   = ProtoField.uint32("chess_udp.seq", "Sequence Number", base.DEC)
local f_udp_ply   = ProtoField.uint32("chess_udp.ply", "Ply", base.DEC)
local f_udp_json  = ProtoField.string("chess_udp.payload", "JSON Payload")
chess_udp.fields = { f_udp_magic, f_udp_type, f_udp_room, f_udp_seq, f_udp_ply, f_udp_json }

-- Tái sử dụng bộ giải mã JSON tích hợp sẵn của Wireshark để bung cây thuộc tính chi tiết
local json_dissector = Dissector.get("json")

-- Hàm phụ trợ trích giá trị chuỗi theo khóa từ chuỗi JSON mà không cần thư viện ngoài
local function json_str_field(payload, key)
    return payload:match('"' .. key .. '"%s*:%s*"([^"]*)"')
end

-- Hàm phụ trợ trích giá trị số nguyên (kể cả số âm) theo khóa từ chuỗi JSON
local function json_num_field(payload, key)
    local v = payload:match('"' .. key .. '"%s*:%s*(%-?%d+)')
    return v and tonumber(v) or nil
end

-- Hàm giải mã khung TCP: xử lý framing 4-byte uint32 Big-Endian trên dòng byte TCP
function chess_tcp.dissector(buffer, pinfo, tree)
    local total_len = buffer:len()
    if total_len == 0 then return 0 end

    local offset = 0
    local summaries = {}

    -- Lặp qua từng khung vì một segment TCP có thể chứa nhiều bản tin ghép liền nhau (coalesced)
    while offset < total_len do
        local remain = total_len - offset
        -- Bước 1: Kiểm tra đủ 4 byte header độ dài (uint32 network byte order / Big-Endian)
        if remain < 4 then
            -- Yêu cầu Wireshark chờ thêm segment tiếp theo vì header đang bị cắt dở giữa gói
            pinfo.desegment_offset = offset
            pinfo.desegment_len = DESEGMENT_ONE_MORE_SEGMENT
            return
        end

        -- Bước 2: Đọc độ dài payload theo Big-Endian và kiểm tra ngưỡng an toàn (<= 65536 byte)
        local frame_len = buffer(offset, 4):uint()
        if frame_len == 0 or frame_len > 65536 then
            local bad = tree:add(chess_tcp, buffer(offset, remain), "Chess TCP (Invalid Frame Length: " .. frame_len .. ")")
            bad:add(f_tcp_len, buffer(offset, 4))
            pinfo.cols.protocol = "CHESS-TCP"
            pinfo.cols.info = "INVALID_FRAME_LEN=" .. frame_len
            return total_len
        end

        -- Bước 3: Chờ thêm byte nếu toàn bộ phần thân JSON của khung chưa tới đủ
        if remain < 4 + frame_len then
            pinfo.desegment_offset = offset
            pinfo.desegment_len = (4 + frame_len) - remain
            return
        end

        -- Bước 4: Tách payload JSON, dựng cây giải mã và chuyển tiếp cho JSON dissector gốc
        local payload_tvb = buffer(offset + 4, frame_len)
        local payload_str = payload_tvb:string()
        local msg_type = json_str_field(payload_str, "type") or "UNKNOWN"
        local req_id = json_str_field(payload_str, "request_id")

        local subtree = tree:add(chess_tcp, buffer(offset, 4 + frame_len),
            string.format("Chess TCP Frame [%s] (%d bytes)", msg_type, frame_len))
        subtree:add(f_tcp_len, buffer(offset, 4))
        subtree:add(f_tcp_type, payload_tvb, msg_type)
        if req_id then
            subtree:add(f_tcp_reqid, payload_tvb, req_id)
        end
        subtree:add(f_tcp_json, payload_tvb, payload_str)
        if json_dissector then
            json_dissector:call(payload_tvb:tvb(), pinfo, subtree)
        end

        -- Ghi tóm tắt từng khung để hiển thị rõ khi nhiều bản tin cùng nằm trong một segment
        local tag = msg_type
        if req_id then tag = tag .. " req=" .. req_id end
        table.insert(summaries, string.format("%s (%dB)", tag, frame_len))

        offset = offset + 4 + frame_len
    end

    pinfo.cols.protocol = "CHESS-TCP"
    pinfo.cols.info = table.concat(summaries, " | ")
    return offset
end

-- Hàm giải mã datagram UDP Spectator: nhận diện magic "CHESSUDP" và bóc tách các trường đồng bộ trạng thái
function chess_udp.dissector(buffer, pinfo, tree)
    local len = buffer:len()
    if len == 0 then return 0 end

    -- Bước 1: Chỉ nhận diện gói UDP của ứng dụng khi chứa đúng magic "CHESSUDP"
    local payload_str = buffer():string()
    local magic = json_str_field(payload_str, "magic")
    if magic ~= "CHESSUDP" then return 0 end

    -- Bước 2: Bóc tách loại gói (UDP_HELLO / UDP_STATE), mã phòng, số thứ tự seq và số nước ply
    local msg_type = json_str_field(payload_str, "type") or "UDP_UNKNOWN"
    local room_id = json_num_field(payload_str, "room_id")
    local seq = json_num_field(payload_str, "seq")
    local ply = json_num_field(payload_str, "ply")

    -- Bước 3: Thêm các trường header logic UDP Spectator vào cây phân tích gói tin của Wireshark
    local subtree = tree:add(chess_udp, buffer(),
        string.format("Chess UDP [%s] (%d bytes)", msg_type, len))
    subtree:add(f_udp_magic, buffer(), magic)
    subtree:add(f_udp_type, buffer(), msg_type)
    if room_id then subtree:add(f_udp_room, buffer(), room_id) end
    if seq then subtree:add(f_udp_seq, buffer(), seq) end
    if ply then subtree:add(f_udp_ply, buffer(), ply) end
    subtree:add(f_udp_json, buffer(), payload_str)
    if json_dissector then
        json_dissector:call(buffer, pinfo, subtree)
    end

    -- Bước 4: Cập nhật cột Protocol và Info để dễ quan sát seq tăng dần khi lọc UDP_STATE
    pinfo.cols.protocol = "CHESS-UDP"
    local info = msg_type
    if room_id then info = info .. " room=#" .. room_id end
    if seq then info = info .. " seq=" .. seq end
    if ply then info = info .. " ply=" .. ply end
    pinfo.cols.info = string.format("%s (%dB)", info, len)
    return len
end

-- Đăng ký dissector mặc định cho cổng TCP 5555 và UDP 5556 của Chess Network Lab
local tcp_table = DissectorTable.get("tcp.port")
tcp_table:add(5555, chess_tcp)

local udp_table = DissectorTable.get("udp.port")
udp_table:add(5556, chess_udp)
