# yonder_host_build.sh — sourced by the suites that run yonder's own window
# headless, never run: it builds a binary from a test unit that includes
# yonder.c (the headless binding, tools/test_yonder_scripts_host.c, which
# fakes the OS around it) and every library the window links, under ASan
# and UBSan.
#
#   . tools/yonder_host_build.sh        (after cd to the top of the tree)
#   yonder_host_build "$work" <unit.c> <binary> [flags for the unit alone]
#
# YONDER_HOST_UNITS names more sources of the suite's own, built beside the
# unit as translation units of their own (the replay runner's file door).
#
# A failed build says so on stderr and answers 2, not only in a log nobody
# reads: a mutant harness counts any failure as its catch.

. tools/host_build.sh

yonder_host_build() {
    local work=$1 unit=$2 binary=$3
    shift 3
    if ! make -C userland -j"${HOST_BUILD_JOBS:-4}" js-runtime-test > "$work/build.log" 2>&1; then
        tail -n 20 "$work/build.log" >&2
        echo "yonder host: the JS runtime did not build (whole log: $work/build.log)" >&2
        return 2
    fi
    host_flags=(-O1 -g -std=gnu11 -Wall -Wextra -Werror -ffreestanding -fno-builtin
        -ffunction-sections -fdata-sections -fno-tree-loop-distribute-patterns
        -fno-stack-protector -DOS64_HOST_SYSCALL_HOOK -DOS64_JS_TARGET '-DLIBDOM_AUDIO_JS="userland/libdom/audio_context.js"' '-DLIBDOM_STREAMS_JS="userland/libdom/streams.js"' '-DLIBJS_INTL_DIR="userland/libjs/intl/"'
        -Iuserland/libpng/include -Iuserland/libcanvas/include -Iuserland/libdraw2d/include -Iuserland/libxml/include -Iuserland/libsvg/include -Iuserland/libmath/include -Iuserland/libjs/port -Iuserland/libjs/include
        -Iuserland/libdom/include -Iuserland/libhtml/include -Iuserland/libpage/include
        -Iuserland/libflow/include -Iuserland/libgarb/include -Iuserland/libway/include -Iuserland/libway
        -Iuserland/libfetch/include -Iuserland/libimage/include -Iuserland/libwebp/include -Iuserland/libgzip/include
        -Iuserland/libtls/include -Iuserland/libtls/upstream/inc -Iuserland/libflow -Iuserland/apps/yonder
        -Iuserland/libpage/upstream/ryu -Iuserland/libos64/include -Iuserland/libos64
        -Iuserland/libmedia/include -Iabi/include -Itools -Itools/fonts
        -isystem userland/obj/js/upstream -fsanitize=address,undefined -fno-sanitize-recover=all)
    # Every answer the Window's name index gives, and the whole table once
    # the document has changed, is checked against a walk of the document,
    # and a disagreement stops the run (window_index.inc).
    host_flags+=(-DOS64_DOM_NAME_INDEX_CHECK)
    # JS_ROUND_TRIP=1 builds libjs's round trip (BYTECODE_CACHE.md § 8):
    # every classic script compiled under a name of its own, written, read
    # back under its own and run from what was read, so the suite proves
    # through the bytecode everything it proves.
    if [ "${JS_ROUND_TRIP:-0}" = 1 ]; then host_flags+=(-DOS64_JS_BYTECODE_ROUND_TRIP); fi
    # DOM_GC_STRESS=1: a whole engine collection at each of libdom's safe
    # points (report.c d_safe_point), so every mark is checked by the
    # engine's assertions many times over.
    if [ "${DOM_GC_STRESS:-0}" = 1 ]; then host_flags+=(-DOS64_DOM_GC_STRESS); fi
    # Match the production SVG library membership as geometry modules grow.
    local svg_sources=()
    mapfile -t svg_sources < <(python3 -c '
from pathlib import Path
text = Path("userland/libsvg/library.mk").read_text().replace(chr(92) + chr(10), " ")
for name in text.split("LIBSVG_SRCS := ", 1)[1].splitlines()[0].split():
    print("userland/" + name)
')
    local objects=() source object private
    host_suffix_table "$work" || return 2
    for source in "$unit" ${YONDER_HOST_UNITS:-} "${host_suffix_sources[@]}" tools/test_yonder_gif_host.c tools/test_js_port_calendar.c tools/test_libflow_fonts.c \
        userland/libjs/runtime/runtime.c userland/libjs/runtime/ledger.c userland/libjs/runtime/owner_incarnation.c userland/libjs/runtime/owner_tickets.c userland/libjs/intl/intl.c userland/libdom/{core,node,collection,content,inner_text,event,timer,task_number,window,geometry,classic,chrome,style,mixin,modern,view}.c \
        userland/libdom/{storage,performance,url,encoding,screen,base64,implementation,attr,all}.c \
        userland/libdom/{exception,abort,blob,blob_url,file_reader,worker,fetch,xhr,browsing,crypto,subtle,subtle_core,report,document,frames,data_transfer,families,trusted_types,trusted_check,webgpu,notification,dictionary,meta_policies,clone,clone_pack,message,idle,animation,webanimation,pointer,state_chain,options,selection,importmap,controls,elements,members,tables,forms,validity,compare,sheets,rules,point,rect,intersection,resize,kept,css,name_only,svg_geometry,image_data,image_bitmap,canvas,canvas_path,canvas_path2d,canvas_text,canvas_image,mutation,custom,observer,streams,walker,shadow,adopted,range,data_nodes,hit,audio_buffer,audio_context,media,mse,video,media_session,fullscreen,focus}.c \
        userland/apps/yonder/{scripts,census,modules,bytecode,importmap,script_decode,geometry,paint,paint_cache,keep,canvas_keep,scratch,scale,warp,filter,agent,bar,diag,svg,svg_document,local_read,picture,bitmap_decode,sheet,download,download_job,favorite_dialog,player,offer,live_span,strip,frame_plan,plane_place,plane_blend,outlive,page_keeper,task_order,load_order,load_timeline,thread_reading,slow_observer,slow_task}.c \
        "${svg_sources[@]}" userland/libdraw2d/gradient.c userland/libdraw2d/paint.c userland/libdraw2d/stroke.c userland/libdraw2d/blur.c userland/libpng/encode.c userland/libpng/png.c userland/libgzip/inflate.c userland/libgzip/zlib.c userland/libos64/crc32.c userland/libcanvas/gradient.c userland/libcanvas/core.c userland/libcanvas/path.c userland/libcanvas/shadow.c \
        userland/apps/yonder/storage.c userland/apps/yonder/cookies.c userland/apps/yonder/links.c userland/apps/yonder/admit.c \
        userland/apps/yonder/worker.c \
        userland/apps/yonder/owl.c \
        userland/libhtml/{core,encoding,tokenizer,tree,dom,fragment,serialize,serialize_xml,xml,shadow,range}.c userland/libxml/xml.c \
        userland/libpage/{core,state,resolve,value,submit,encode,refresh,activate,number,range,image_source}.c \
        userland/libpage/upstream/ryu/ryu/d2s.c \
        userland/libflow/{store,attrs,style,motion,transition,dump,boxes,layout,flow,computed}.c \
        userland/libgarb/{tokenize,parse,decode,dump,select,values,props,media,cascade,timing,write}.c \
        userland/libway/session.c userland/libway/origin.c userland/libway/sandbox.c userland/libway/csp.c userland/libway/jar.c userland/libway/cache.c \
        userland/libway/load.c userland/libway/frame_policy.c userland/libway/opener_policy.c userland/libway/permissions_policy.c \
        userland/apps/yonder/trip.c \
        userland/apps/yonder/fetch_job.c userland/apps/yonder/data_url.c userland/apps/yonder/fetch_pipe.c userland/apps/yonder/fetch_ring.c \
        tools/yonder_host_audio.c userland/apps/yonder/live_audio.c userland/libmedia/{media_param,media_graph,media_wave,media_compressor,media_buffer_source,media_channels,media_queue,media_pcm}.c \
        userland/apps/yonder/media_bytes.c userland/apps/yonder/net_record.c \
        tools/yonder_host_menus.c tools/yonder_host_console.c \
        userland/libos64/{str,fmt,bidi,url,arena,ui,ui_controls,ui_list,ui_dropdown,ui_icon,ui_text,ui_font,ui_theme,font_config,font_family,font_provider,font_adopt,text,text_cache,text_decode,text_bitmap,text_draw,draw}.c \
        shared/damage.c; do
        object="$work/${source//\//_}.o"
        private=()
        if [[ "$source" == userland/libdom/* ]]; then private=(-Dd_alloc=dom_fixture_private_alloc); fi
        # A frame's trip runs libway's way_open against the fake libfetch;
        # the unit fakes a picture's whole fetch and a script's cookies
        # itself, so load.c's own of those are linked under other names.
        if [ "$source" = userland/libway/load.c ]; then
            private=(-Dway_fetch_whole=way_fetch_whole_load -Dway_fetch_hooks=way_fetch_hooks_load
                     -Dway_script_cookies=way_script_cookies_load -Dway_script_cookie=way_script_cookie_load)
        fi
        # The kernel's blend, which includes its own header (userland/GNUmakefile's rule for it).
        if [ "$source" = userland/apps/yonder/plane_blend.c ]; then private=(-Ikernel/include); fi
        # A door of the runtime's asked of a frame's member host ends the run
        # here, where yonder refuses it (scripts.c member_refused).
        if [ "$source" = userland/apps/yonder/scripts.c ]; then private=(-DYONDER_SCRIPTS_TRIPWIRES); fi
        # A module map's PENDING count is compared with a walk of the map
        # wherever `owed` is asked, and a disagreement ends the run.
        if [ "$source" = userland/apps/yonder/modules.c ]; then private=(-DYONDER_MODULES_CHECK); fi
        if [ "$source" = "$unit" ]; then private=("$@"); fi
        host_compile "$source" "$object" "${private[@]}"
        objects+=("$object")
    done
    # The BearSSL sources crypto.subtle calls, as libtls configures them
    # (tools/subtle_bearssl.sh): libdom links their objects privately.
    . tools/subtle_bearssl.sh
    for source in "${SUBTLE_BEARSSL_SOURCES[@]}"; do
        object="$work/bearssl-$(basename "$source" .c).o"
        cc -O1 -g -std=gnu11 -fsanitize=address,undefined -fno-sanitize-recover=all "${SUBTLE_BEARSSL_FLAGS[@]}" \
            -c "$source" -o "$object" || return 2
        objects+=("$object")
    done
    # Geometry and optional real-font probes use the production adapters.
    # Rename the real font getter so existing layout probes keep their fake.
    local ft_sources=()
    mapfile -t ft_sources < <(python3 -c '
import sys
sys.path.insert(0,"tools")
import test_freetype_host as ft
for p in sum(ft.sources(),[]):
    print(p.relative_to(ft.REPO))
')
    for source in "${ft_sources[@]}"; do
        local ft_extra=()
        if [[ "$source" = userland/libfreetype/port/backend.c ]]; then
            ft_extra=(-Dos64_freetype_backend_v1=os64_freetype_real_backend_v1)
        fi
        object="$work/${source//\//_}.o"
        host_compile "$source" "$object" "${ft_extra[@]}" -DOS64_FREETYPE_HOSTED -DFT2_BUILD_LIBRARY \
            -Iuserland/libfreetype/port -Iuserland/libfreetype/upstream/include \
            -Wno-unused-variable -Wno-unused-but-set-variable -fcf-protection=none \
            -fno-fast-math -ffp-contract=off -fexcess-precision=standard -mno-avx -mno-fma
        objects+=("$object")
    done
    host_wait || return 2
    local i
    for i in "${!objects[@]}"; do
        if [ "${objects[$i]}" = "$work/userland_libos64_str.c.o" ]; then
            objcopy --localize-symbol=memcpy --localize-symbol=memmove --localize-symbol=memset \
                --localize-symbol=memcmp "${objects[$i]}" "${objects[$i]}-local" || return 2
            objects[$i]="${objects[$i]}-local"
        fi
    done
    local maths
    mapfile -t maths < <(make -s -C userland math-host-flags | python3 -c '
import shlex,sys
for line in sys.stdin:
    if line.startswith("MATH_OBJS="): print("\n".join(shlex.split(line.split("=",1)[1])[0].split()))
')
    cc -fsanitize=address,undefined -pthread -Wl,-z,noexecstack,--gc-sections,--wrap=flow_layout,--wrap=flow_layout_incremental,--wrap=flow_motion_tick,--wrap=flow_motion_pending_in,--wrap=flow_incomplete,--wrap=yonder_frame_rendering_next,--wrap=os64_js_create_with_teardown,--wrap=yonder_scripts_new,--wrap=os64_dom_task_number,--wrap=yonder_scripts_running,--wrap=os64_dom_create_in_realm_with_origin_and_audio,--wrap=os64_dom_context_create,--wrap=os64_dom_depart_finish,--wrap=os64_dom_context_replace,--wrap=os64_dom_storage_due,--wrap=os64_text_font_open,--wrap=os64_text_font_open_base,--wrap=os64_text_font_open_like \
        userland/obj/js/core.o "${maths[@]}" "${objects[@]}" -o "$binary" || return 2
}
