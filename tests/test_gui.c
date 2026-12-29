/*
 * Exercise real GTK widgets/callbacks against a real server in a virtual display.
 *
 * File: tests/test_gui.c
 * Vai trò trong kiến trúc CheckNet (Chess Network Lab):
 *   Bộ kiểm thử tích hợp giao diện GTK4 (E2E GUI test) chạy hai tiến trình client
 *   thật ("Loc" và "Viet") kết nối TCP tới server thật trên màn hình ảo (Xvfb/Wayland),
 *   giả lập thao tác bấm widget, gửi lời mời thách đấu, chấp nhận và chơi trọn ván
 *   chiếu hết Fool's Mate, cuối cùng xác minh khóa bàn cờ và chụp ảnh màn hình PNG.
 * Luồng xử lý chính:
 *   1. Nhúng mã nguồn client/main.c bằng kỹ thuật đổi tên hàm main thành chess_client_entry
 *      để tái sử dụng trực tiếp cấu trúc app và các callback GTK thật.
 *   2. Hàm test_activate() thiết lập tên người chơi/cổng, bấm nút Kết nối và cài timer tick().
 *   3. Hàm tick() chạy mỗi 100ms như máy trạng thái (phase 0..4) điều khiển toàn bộ ván đấu.
 */
#include <stdio.h>
/* Đổi tên hàm main của client trước khi include để tránh đụng độ với hàm main của test_gui */
#define main chess_client_entry
#include "../client/main.c"
#undef main

/* Tên người chơi ("Loc" cầm Trắng hoặc "Viet" cầm Đen) và cổng TCP máy chủ lấy từ argv */
static const char *test_name,*test_port;
/* phase: pha máy trạng thái (0..4); moves: số nước đã bấm; success: cờ chụp ảnh & đạt test */
static int phase,moves,success;
/* Bản sao trạng thái bàn cờ 64 ô trước khi bấm nước đi để phát hiện bản tin STATE mới từ server */
static char before_board[65];
/* deadline: mốc thời gian hết hạn tối đa (20s); finished_at: thời điểm kết thúc ván */
static gint64 deadline,finished_at;

/**
 * @brief Chuyển tọa độ ô cờ đại số (ví dụ "e2") thành chỉ số 0..63 theo góc nhìn bàn cờ Trắng.
 * @param s Con trỏ tới chuỗi ký hiệu ô cờ (ít nhất 2 ký tự: cột 'a'..'h', hàng '1'..'8').
 * @return Chỉ số ô từ 0 (a8) đến 63 (h1).
 */
static int square_index(const char *s){return ('8'-s[1])*8+s[0]-'a';}

/**
 * @brief Giả lập thao tác người dùng click chọn ô xuất phát và ô đích trên lưới nút GTK.
 * @param uci Chuỗi nước đi UCI 4 ký tự (ví dụ: "f2f3", "d8h4").
 * @return Không trả về (void).
 */
static void click_move(const char *uci){
    /* Bước 1: Tính chỉ số ô nguồn a và ô đích b theo góc nhìn chuẩn */
    int a=square_index(uci),b=square_index(uci+2);
    /* Bước 2: Nếu client đang cầm quân Đen (app.my_side != 0), đảo ngược chỉ số ô theo bàn cờ xoay */
    if(app.my_side){a=63-a;b=63-b;}
    /* Bước 3: Phát tín hiệu "clicked" lên lần lượt hai GtkButton tương ứng */
    g_signal_emit_by_name(app.squares[a],"clicked");
    g_signal_emit_by_name(app.squares[b],"clicked");
}

/**
 * @brief Chụp lại nội dung hiển thị hiện tại của cửa sổ GTK chính và lưu thành tệp PNG.
 * @return 1 nếu dựng render node và lưu tệp PNG thành công, 0 nếu thất bại.
 */
static int capture(void){
    /* Bước 1: Lấy kích thước cửa sổ và tạo snapshot từ GdkPaintable của widget cửa sổ */
    int width=gtk_widget_get_width(app.window),height=gtk_widget_get_height(app.window);
    GdkPaintable *paintable=gtk_widget_paintable_new(app.window);GtkSnapshot *snapshot=gtk_snapshot_new();
    gdk_paintable_snapshot(paintable,GDK_SNAPSHOT(snapshot),width,height);
    /* Bước 2: Chuyển snapshot thành GskRenderNode rồi giải phóng paintable */
    GskRenderNode *node=gtk_snapshot_free_to_node(snapshot);g_object_unref(paintable);
    if(!node)return 0;
    /* Bước 3: Dùng renderer gốc của cửa sổ để kết xuất thành GdkTexture và lưu PNG theo test_name */
    GskRenderer *renderer=gtk_native_get_renderer(GTK_NATIVE(app.window));
    GdkTexture *texture=gsk_renderer_render_texture(renderer,node,NULL);gsk_render_node_unref(node);
    char path[128];g_snprintf(path,sizeof(path),"build/gui-%s.png",test_name);
    int ok=gdk_texture_save_to_png(texture,path);g_object_unref(texture);return ok;
}

/**
 * @brief Hàm timer định kỳ (100ms) điều phối kịch bản kiểm thử GUI theo máy trạng thái.
 * @param data Con trỏ tới GtkApplication đang chạy vòng lặp sự kiện chính.
 * @return G_SOURCE_CONTINUE để tiếp tục lặp, hoặc G_SOURCE_REMOVE khi hoàn tất hoặc lỗi.
 */
static gboolean tick(gpointer data){
    GtkApplication *application=data;gint64 now=g_get_monotonic_time();
    /* Bước 1: Kiểm tra quá thời gian chờ tối đa (20 giây) để tránh treo CI */
    if(now>deadline){g_printerr("GUI timeout %s: %s\n",test_name,gtk_label_get_text(GTK_LABEL(app.status)));g_application_quit(G_APPLICATION(application));return G_SOURCE_REMOVE;}
    /* Xác định vai trò bên Trắng ("Loc") hay bên Đen ("Viet") */
    int white=!strcmp(test_name,"Loc");
    /* Bước 2: Khi ván kết thúc trong phase 2 hoặc 3, xác minh nhãn kết quả chiếu hết và trạng thái khóa bàn cờ */
    if((phase==2 || phase==3) && !app.playing && moves>0){
        const char *result=gtk_label_get_text(GTK_LABEL(app.result));
        if(!strstr(result,"0-1") || (!strstr(result,"Chiếu hết") && !strstr(result,"checkmate"))){g_printerr("Wrong result %s\n",result);g_application_quit(G_APPLICATION(application));return G_SOURCE_REMOVE;}
        if(gtk_widget_get_sensitive(app.squares[0])||gtk_widget_get_sensitive(app.resign)){g_printerr("Board not locked\n");g_application_quit(G_APPLICATION(application));return G_SOURCE_REMOVE;}
        finished_at=now;phase=4;
    }
    /* Bước 3: Điều phối chuyển pha của máy trạng thái kịch bản */
    if(phase==0 && app.connected){
        /* Pha 0: Đã kết nối TCP; Trắng chờ đủ >= 2 người chơi trong danh sách rồi mời "Viet", Đen bấm Chấp nhận */
        if(white){
            int count=0;for(GtkWidget *c=gtk_widget_get_first_child(app.players);c;c=gtk_widget_get_next_sibling(c))count++;
            if(count>=2){gtk_editable_set_text(GTK_EDITABLE(app.target),"Viet");g_signal_emit_by_name(app.challenge,"clicked");phase=1;}
        }else if(gtk_widget_get_sensitive(app.accept)){g_signal_emit_by_name(app.accept,"clicked");phase=1;}
    }else if(phase==1 && app.playing)phase=2; /* Pha 1->2: Ván đấu đã bắt đầu */
    else if(phase==2){
        /* Pha 2: Khi đúng lượt mình, lưu bàn cờ hiện tại rồi click nước đi kịch bản Fool's Mate */
        if(app.playing && !strcmp(app.turn,white?"white":"black")){
            /* Wait for STATE confirming each previous move before clicking again. */
            memcpy(before_board,app.board,65);
            if(moves==0){click_move(white?"f2f3":"e7e5");moves=1;phase=3;}
            else if(moves==1){click_move(white?"g2g4":"d8h4");moves=2;phase=3;}
        }
    }else if(phase==3){
        /* Pha 3: Chờ gói STATE từ server làm thay đổi app.board mới quay lại pha 2 */
        if(strcmp(app.board,before_board)!=0)phase=2;
    }else if(phase==4 && now-finished_at>500000){
        /* Pha 4: Đợi 500ms cho giao diện ổn định sau chiếu hết rồi chụp ảnh, in kết quả và thoát */
        success=capture();g_print("%s GUI %s: invitation, board clicks, real TCP, checkmate, locked board, screenshot\n",success?"PASS":"FAIL",test_name);
        g_application_quit(G_APPLICATION(application));return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

/**
 * @brief Callback kích hoạt của GtkApplication: dựng UI client, điền tên/cổng và bấm Kết nối.
 * @param application Con trỏ tới GtkApplication đang khởi chạy.
 * @param data        Tham số người dùng không sử dụng.
 * @return Không trả về (void).
 */
static void test_activate(GtkApplication *application,gpointer data){
    (void)data;activate(application,NULL);gtk_editable_set_text(GTK_EDITABLE(app.name),test_name);gtk_editable_set_text(GTK_EDITABLE(app.port),test_port);
    g_signal_emit_by_name(app.connect,"clicked");g_timeout_add(100,tick,application);
}

/**
 * @brief Điểm vào chính của trình kiểm thử GUI E2E.
 * @param argc Số lượng tham số dòng lệnh (yêu cầu đúng 3).
 * @param argv Mảng tham số: argv[1] là tên ("Loc" hoặc "Viet"), argv[2] là cổng TCP server.
 * @return 0 nếu toàn bộ kịch bản GUI và chụp ảnh thành công, 1 nếu sai tham số hoặc thất bại.
 */
int main(int argc,char **argv){
    /* Bước 1: Kiểm tra đối số dòng lệnh và đặt thời hạn tối đa 20 giây */
    if(argc!=3){fprintf(stderr,"test-gui Loc|Viet port\n");return 1;}
    test_name=argv[1];test_port=argv[2];deadline=g_get_monotonic_time()+20000000;
    /* Bước 2: Khởi tạo thư viện mạng và các hàng đợi bất đồng bộ cho luồng mạng của client */
    if(net_init())return 1;
    app.incoming=g_async_queue_new();app.outgoing=g_async_queue_new();
    /* Bước 3: Tạo GtkApplication không duy nhất để chạy song song 2 tiến trình test trên cùng máy */
    GtkApplication *application=gtk_application_new("vn.networklab.chess.test",G_APPLICATION_NON_UNIQUE);
    g_signal_connect(application,"activate",G_CALLBACK(test_activate),NULL);
    /* Chỉ truyền argv[0] để GTK không báo lỗi đối số test riêng (tên, cổng) */
    char *args[]={argv[0],NULL};g_application_run(G_APPLICATION(application),1,args);
    /* Bước 4: Ra hiệu dừng luồng mạng nền, chờ join và dọn sạch hai hàng đợi JSON */
    app.closing=TRUE;g_atomic_int_set(&app.stop,1);if(app.worker)g_thread_join(app.worker);
    cJSON *j;while((j=g_async_queue_try_pop(app.incoming)))cJSON_Delete(j);while((j=g_async_queue_try_pop(app.outgoing)))cJSON_Delete(j);
    g_async_queue_unref(app.incoming);g_async_queue_unref(app.outgoing);g_object_unref(application);return success?0:1;
}
