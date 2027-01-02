# dom_host_sources.sh — sourced by tools/test_dom_host.sh and
# tools/test_dom_threads_host.sh, never run: what libdom is built from on
# the host, so the two harnesses build the same library.
#
#   dom_host_libdom    libdom's units, each userland/libdom/<name>.c
#   dom_host_support   what libdom links against beside the engine: the
#                      runtime, libos64's pieces, the document, the page
#                      state, Web Audio's graph (libmedia), styles, SVG,
#                      canvas and the calendar's clock
#                      stand-in (test_js_port_calendar.c); a harness adds
#                      host_suffix_sources (tools/host_build.sh) and its
#                      own driver
dom_host_libdom=(core node collection content inner_text event timer task_number window geometry classic chrome style mixin modern view
    storage performance url encoding screen base64 implementation attr all exception abort blob fetch xhr
    browsing crypto subtle subtle_core report document frames data_transfer families trusted_types trusted_check webgpu notification dictionary meta_policies clone clone_pack message idle animation webanimation pointer state_chain options selection importmap controls elements members tables
    forms validity compare custom observer streams
    sheets rules point rect intersection resize kept css name_only svg_geometry image_data image_bitmap canvas canvas_path canvas_path2d canvas_text canvas_image mutation walker shadow adopted range data_nodes hit audio_buffer audio_context media mse video media_session fullscreen focus blob_url file_reader worker)
dom_host_support=(userland/libjs/runtime/runtime.c userland/libjs/runtime/ledger.c userland/libjs/runtime/owner_incarnation.c userland/libjs/runtime/owner_tickets.c userland/libjs/intl/intl.c userland/libos64/str.c userland/libos64/fmt.c
    userland/libos64/text.c userland/libos64/text_cache.c userland/libos64/text_decode.c userland/libos64/text_bitmap.c
    userland/libos64/bidi.c userland/libos64/url.c userland/libos64/arena.c tools/test_js_port_calendar.c
    userland/libhtml/{core,encoding,tokenizer,tree,dom,fragment,serialize,serialize_xml,shadow,range}.c userland/libxml/xml.c
    userland/libpage/{core,state,resolve,value,submit,encode,refresh,activate,number,range}.c
    userland/libmedia/{media_param,media_graph,media_wave,media_compressor,media_buffer_source,media_channels}.c
    userland/libpage/upstream/ryu/ryu/d2s.c
    userland/libgarb/{tokenize,parse,decode,dump,select,values,props,media,cascade,timing,write}.c
    userland/libsvg/{core,path,geometry,bounds,hit,measure,stroke,scene,paint,gradient,cache}.c
    userland/libway/origin.c userland/libway/sandbox.c userland/libway/csp.c userland/libcanvas/gradient.c userland/libcanvas/core.c userland/libcanvas/path.c userland/libcanvas/shadow.c userland/libdraw2d/gradient.c userland/libdraw2d/paint.c userland/libdraw2d/stroke.c userland/libdraw2d/blur.c userland/libpng/encode.c userland/libos64/crc32.c)
