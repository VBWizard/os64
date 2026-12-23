#include "internal.h"

/* THE MODERN WEB'S TABLE (MODERN_WEB.md § How the slices run side by side).
 * Every global the arc adds to window is installed by a row here, or by
 * shadow trees' install, which this walk runs under a switch of its own
 * (d_shadow_install), and nowhere else, so os64_dom_options_t.modern
 * removes all of it at once: with
 * the option clear the walk does not run, and a name that is not installed
 * is a name a page's feature detection finds missing, which is the point
 * (rule 1: a surface either exists whole or does not exist). What the
 * switch takes away is the table's names and what its rows put on them;
 * the prototype chain's levels are the same with it on or off.
 *
 * A row is the names it puts on window and the installer that puts them
 * there; a slice adds its file and its row. A GlobalEventHandlers or
 * WindowEventHandlers name a row lists is the exception: event.c
 * installs those together, in the
 * order other browsers list them, under the same switch (handler_on), and
 * the row of the feature that fires the event lists it, or a row with no
 * installer lists it when no feature's row does. The names are the
 * row's whole promise: the DOM host holds every row to them, comparing
 * window's own names with the option set and clear
 * (tools/test_dom_modern.inc), so a name a row installs without listing,
 * or lists without installing, fails the suite. The rows run in order,
 * once, at creation, after the classic window is whole; a row that fails
 * fails the creation, as every installer does. */

typedef struct {
    const char *const *names;   /* NULL-terminated */
    int (*install)(os64_dom_t *dom, JSContext *ctx, JSValueConst global);
} DModernRow;

static const DModernRow kModern[] = {
    {(const char *const[]){"Node", "CharacterData", "Text", "Comment", "DocumentFragment", "Document",
                           "DocumentType", "Attr", "NamedNodeMap", "NodeList", "HTMLCollection",
                           "DOMTokenList", "DOMStringMap", "HTMLAllCollection", "Element", "SVGElement",
                           "MathMLElement", "HTMLElement", "HTMLFormElement", "HTMLInputElement",
                           "HTMLTextAreaElement", "HTMLSelectElement", "HTMLOptionElement",
                           "HTMLOptGroupElement", "HTMLTemplateElement", "HTMLButtonElement",
                           "HTMLImageElement", "HTMLScriptElement", "HTMLAnchorElement",
                           "HTMLLinkElement", "HTMLLabelElement", "HTMLFieldSetElement",
                           "HTMLLegendElement", "HTMLOutputElement", "HTMLStyleElement",
                           "HTMLMetaElement", "HTMLCanvasElement", "HTMLUnknownElement", "HTMLTimeElement",
                           "HTMLDivElement", "HTMLBodyElement", "HTMLOListElement", "HTMLHeadElement",
                           "HTMLDataElement", "HTMLLIElement", "HTMLAreaElement", "HTMLBaseElement",
                           "HTMLMapElement", "HTMLModElement", "HTMLQuoteElement", "HTMLTableCellElement",
                           "HTMLTableColElement", "HTMLTableElement", "HTMLTableRowElement",
                           "HTMLTableSectionElement", "HTMLUListElement", "HTMLBRElement", "HTMLDListElement",
                           "HTMLDirectoryElement", "HTMLFontElement", "HTMLHRElement", "HTMLHeadingElement",
                           "HTMLHtmlElement", "HTMLMenuElement", "HTMLParagraphElement", "HTMLPreElement",
                           "HTMLSpanElement", "HTMLTableCaptionElement", "HTMLTitleElement", "HTMLSourceElement", NULL},
     d_interfaces_install},
    /* After the interfaces row, whose HTMLElement its interface inherits. */
    {(const char *const[]){"HTMLIFrameElement", NULL}, d_frames_install},
    /* AUDIO_YONDER.md: the media element, after the interfaces row, whose
     * HTMLElement its interface inherits; the media events' handlers on
     * window with it; HTMLVideoElement, which plays sound and no picture
     * (§ Y.4); TextTrackList, a media element's always-empty textTracks. */
    {(const char *const[]){"HTMLMediaElement", "HTMLAudioElement", "HTMLVideoElement", "MediaError", "TimeRanges",
                           "TextTrackList", "Audio",
                           "onloadstart", "onprogress", "onsuspend", "onabort", "onemptied", "onstalled",
                           "onloadedmetadata", "onloadeddata", "oncanplay", "oncanplaythrough", "onplaying",
                           "onwaiting", "onseeking", "onseeked", "onended", "ondurationchange", "ontimeupdate",
                           "onplay", "onpause", "onratechange", "onvolumechange", NULL},
     d_media_elements_install},
    /* CDATASection and ProcessingInstruction, over the row above's Text
     * and CharacterData, with Document's createCDATASection and
     * createProcessingInstruction (data_nodes.c). */
    {(const char *const[]){"CDATASection", "ProcessingInstruction", NULL}, d_data_install},
    {(const char *const[]){"scrollX", "pageXOffset", "scrollY", "pageYOffset", "innerWidth",
                           "innerHeight", "screenX", "screenLeft", "screenY", "screenTop", "outerWidth",
                           "outerHeight", "scroll", "scrollTo",
                           "scrollBy", "onscroll", "onresize", "focus", "blur", NULL},
     d_view_install},
    /* CSSOM View § 7: an element's scroll, members of Element's prototype
     * and none of window's (as P1-Da's row); scrollLeft and scrollTop gain
     * setters beside the classic getters. */
    {(const char *const[]){NULL}, d_element_scroll_install},
    {(const char *const[]){"matchMedia", "MediaQueryList", "MediaQueryListEvent", NULL}, d_media_install},
    {(const char *const[]){"getComputedStyle", "CSSStyleDeclaration", NULL}, d_computed_install},
    {(const char *const[]){"onpopstate", "onhashchange", "PopStateEvent", "HashChangeEvent", NULL},
     d_history_install},
    /* 0f's P7: location, history and navigator as their interfaces', after
     * the history row, whose members History.prototype takes. */
    {(const char *const[]){"Location", "History", "Navigator", "PluginArray", "MimeTypeArray", "Plugin",
                           "MimeType", NULL},
     d_window_objects_install},
    /* AUDIO_YONDER.md § Y.6: navigator.mediaSession, after the row above,
     * whose Navigator.prototype it joins. */
    {(const char *const[]){"MediaSession", "MediaMetadata", NULL}, d_media_session_install},
    /* VIDEO.md § 9: the Fullscreen API, members of Element's and Document's
     * prototypes and none of window's, so the row lists no name (as P1-Da's
     * document row). */
    {(const char *const[]){NULL}, d_fullscreen_install},
    {(const char *const[]){"localStorage", "sessionStorage", "Storage", NULL}, d_storage_install},
    {(const char *const[]){"performance", "Performance", "PerformanceEntry", "PerformanceMark",
                           "PerformanceMeasure", "PerformanceResourceTiming", "PerformanceNavigationTiming",
                           "PerformanceTiming", "PerformanceNavigation", NULL},
     d_performance_install},
    /* After the performance row, whose entries it is told of. */
    {(const char *const[]){"PerformanceObserver", "PerformanceObserverEntryList", NULL},
     d_performance_observers_install},
    {(const char *const[]){"URL", "URLSearchParams", NULL}, d_url_install},
    {(const char *const[]){"TextEncoder", "TextDecoder", NULL}, d_encoding_install},
    {(const char *const[]){"screen", "devicePixelRatio", "Screen", "ScreenOrientation", NULL}, d_screen_install},
    {(const char *const[]){"btoa", "atob", NULL}, d_base64_install},
    {(const char *const[]){"DOMImplementation", "DOMParser", "XMLSerializer", NULL}, d_implementation_install},
    {(const char *const[]){"DOMException", NULL}, d_exception_install},
    {(const char *const[]){"AbortController", "AbortSignal", NULL}, d_abort_install},
    {(const char *const[]){"Blob", "File", "FormData", "FileList", NULL}, d_blob_install},
    {(const char *const[]){"fetch", "Headers", "Request", "Response", NULL}, d_fetch_install},
    {(const char *const[]){"XMLHttpRequest", "XMLHttpRequestEventTarget", "XMLHttpRequestUpload", "ProgressEvent",
                           NULL},
     d_xhr_install},
    /* After the blob row, whose Blobs it reads; its events are the XHR
     * row's ProgressEvents. */
    {(const char *const[]){"FileReader", NULL}, d_file_reader_install},
    {(const char *const[]){"opener", "closed", "clientInformation", "isSecureContext", "frameElement", "origin",
                           "crossOriginIsolated", "originAgentCluster", "close", "moveTo", "moveBy", "resizeTo",
                           "resizeBy", "captureEvents", "releaseEvents", "queueMicrotask", "open", "ononline",
                           "onoffline", "onlanguagechange", NULL},
     d_browsing_install},
    {(const char *const[]){"locationbar", "menubar", "personalbar", "scrollbars", "statusbar", "toolbar", "BarProp",
                           NULL},
     d_bars_install},
    {(const char *const[]){"external", "External", NULL}, d_external_install},
    /* After the encoding row, whose DataView it tells a view by. The two
     * interfaces are [SecureContext], installed on a secure page only. */
    {(const char *const[]){"crypto", "Crypto", "SubtleCrypto", "CryptoKey", NULL}, d_crypto_install},
    {(const char *const[]){"DOMPointReadOnly", "DOMPoint", NULL}, d_point_install},
    {(const char *const[]){"DOMRectReadOnly", "DOMRect", "DOMRectList", NULL}, d_rect_install},
    /* The interfaces that are a name and no more (name_only.c), after the
     * interfaces row, whose SVGElement the SVG rows inherit. */
    {(const char *const[]){"SVGAElement", "SVGAngle", "SVGAnimateElement", "SVGAnimateMotionElement",
                           "SVGAnimateTransformElement", "SVGAnimatedAngle", "SVGAnimatedBoolean",
                           "SVGAnimatedEnumeration", "SVGAnimatedInteger", "SVGAnimatedLength",
                           "SVGAnimatedLengthList", "SVGAnimatedNumber", "SVGAnimatedNumberList",
                           "SVGAnimatedPreserveAspectRatio", "SVGAnimatedRect", "SVGAnimatedString",
                           "SVGAnimatedTransformList", "SVGAnimationElement", "SVGCircleElement",
                           "SVGClipPathElement", "SVGComponentTransferFunctionElement", "SVGDefsElement",
                           "SVGDescElement", "SVGEllipseElement", "SVGFEBlendElement", "SVGFEColorMatrixElement",
                           "SVGFEComponentTransferElement", "SVGFECompositeElement", "SVGFEConvolveMatrixElement",
                           "SVGFEDiffuseLightingElement", "SVGFEDisplacementMapElement", "SVGFEDistantLightElement",
                           "SVGFEDropShadowElement", "SVGFEFloodElement", "SVGFEFuncAElement", "SVGFEFuncBElement",
                           "SVGFEFuncGElement", "SVGFEFuncRElement", "SVGFEGaussianBlurElement", "SVGFEImageElement",
                           "SVGFEMergeElement", "SVGFEMergeNodeElement", "SVGFEMorphologyElement",
                           "SVGFEOffsetElement", "SVGFEPointLightElement", "SVGFESpecularLightingElement",
                           "SVGFESpotLightElement", "SVGFETileElement", "SVGFETurbulenceElement", "SVGFilterElement",
                           "SVGForeignObjectElement", "SVGGElement", "SVGGeometryElement", "SVGGradientElement",
                           "SVGGraphicsElement", "SVGImageElement", "SVGLength", "SVGLengthList", "SVGLineElement",
                           "SVGLinearGradientElement", "SVGMPathElement", "SVGMarkerElement", "SVGMaskElement",
                           "SVGMatrix", "SVGMetadataElement", "SVGNumber", "SVGNumberList", "SVGPathElement",
                           "SVGPatternElement", "SVGPoint", "SVGPointList", "SVGPolygonElement",
                           "SVGPolylineElement", "SVGPreserveAspectRatio", "SVGRadialGradientElement", "SVGRect",
                           "SVGRectElement", "SVGSVGElement", "SVGScriptElement", "SVGSetElement", "SVGStopElement",
                           "SVGStringList", "SVGStyleElement", "SVGSwitchElement", "SVGSymbolElement",
                           "SVGTSpanElement", "SVGTextContentElement", "SVGTextElement", "SVGTextPathElement",
                           "SVGTextPositioningElement", "SVGTitleElement", "SVGTransform", "SVGTransformList",
                           "SVGUnitTypes", "SVGUseElement", "SVGViewElement", NULL},
     d_name_only_install},
    /* SVGGeometryElement's isPointInFill, a member of the row above's
     * prototype and none of window's (as P1-Da's row). */
    {(const char *const[]){NULL}, d_svg_geometry_install},
    {(const char *const[]){"ImageData", NULL}, d_image_data_install},
    {(const char *const[]){"CanvasRenderingContext2D", "CanvasGradient", "TextMetrics", "Path2D", NULL}, d_canvas_install},
    {(const char *const[]){"onerror", "onunhandledrejection", "onrejectionhandled", "reportError", "ErrorEvent",
                           "PromiseRejectionEvent", NULL},
     d_report_install},
    /* P1-Da: the document's state reads, members of Document's prototype
     * and none of window's, so the row lists no name; the DOM host's chain
     * shape holds them instead (tools/test_dom_modern.inc). */
    {(const char *const[]){NULL}, d_document_install},
    {(const char *const[]){"CustomEvent", NULL}, d_custom_event_install},
    /* Event's composedPath, a member of Event's prototype and none of
     * window's (as P1-Da's row). */
    {(const char *const[]){NULL}, d_event_path_install},
    /* P2b. The clone is read and written through the encoding row's
     * DataView, the blob row's File and the exception row's DOMException,
     * all installed above. */
    {(const char *const[]){"structuredClone", NULL}, d_clone_install},
    /* The Streams standard (streams.c), after the rows its captures take
     * from: TextDecoder and TextEncoder (encoding), queueMicrotask
     * (browsing), AbortController (abort) and structuredClone (clone),
     * which a tee's second branch is cloned by. */
    {(const char *const[]){"ReadableStream", "ReadableStreamDefaultReader", "ReadableStreamDefaultController",
                           "ReadableStreamBYOBReader", "ReadableByteStreamController",
                           "ReadableStreamBYOBRequest", "WritableStream", "WritableStreamDefaultWriter", "WritableStreamDefaultController",
                           "TransformStream", "TransformStreamDefaultController", "ByteLengthQueuingStrategy",
                           "CountQueuingStrategy", "TextDecoderStream", "TextEncoderStream", NULL},
     d_streams_install},
    {(const char *const[]){"postMessage", "onmessage", "onmessageerror", "MessageEvent", "MessagePort", "MessageChannel",
                           NULL}, d_message_install},
    {(const char *const[]){"requestIdleCallback", "cancelIdleCallback", "IdleDeadline", NULL}, d_idle_install},
    {(const char *const[]){"requestAnimationFrame", "cancelAnimationFrame", NULL}, d_animation_install},
    /* WEB_ANIMATIONS.md: Element.animate and what it makes, CSSAnimation
     * and CSSTransition (TRANSITIONS.md § 7), the CSS animation and
     * transition events' interfaces and
     * handlers, and the handlers of DOM's legacy webkit types, after the
     * event row whose Event
     * AnimationPlaybackEvent, AnimationEvent and TransitionEvent inherit. */
    {(const char *const[]){"Animation", "AnimationEffect", "KeyframeEffect", "AnimationTimeline",
                           "DocumentTimeline", "AnimationPlaybackEvent", "CSSAnimation", "CSSTransition",
                           "AnimationEvent", "TransitionEvent",
                           "onanimationstart", "onanimationend", "onanimationiteration", "onanimationcancel",
                           "ontransitionrun", "ontransitionstart", "ontransitionend", "ontransitioncancel",
                           "onwebkitanimationstart", "onwebkitanimationend", "onwebkitanimationiteration",
                           "onwebkittransitionend", NULL},
     d_web_animations_install},
    /* INTERSECTION_OBSERVER.md: after the DOMRect row, whose rects its
     * entries carry. */
    {(const char *const[]){"IntersectionObserver", "IntersectionObserverEntry", NULL}, d_intersections_install},
    {(const char *const[]){"ResizeObserver", "ResizeObserverEntry", "ResizeObserverSize", NULL}, d_resizes_install},
    /* DOM § 6: TreeWalker, NodeIterator and NodeFilter, and Document's two
     * factories. */
    {(const char *const[]){"TreeWalker", "NodeIterator", "NodeFilter", NULL}, d_walkers_install},
    /* 0f's node row: members of Node's, Attr's, Text's and a template's
     * prototypes, none of window's (as P1-Da's row). */
    {(const char *const[]){NULL}, d_nodes_install},
    /* After the interfaces row, whose HTMLCollection its
     * HTMLOptionsCollection inherits. */
    {(const char *const[]){"Option", "HTMLOptionsCollection", NULL}, d_options_install},
    /* 0f's P2 core: the text controls' members, and the Selection; their
     * selection sets fire select. */
    {(const char *const[]){"getSelection", "Selection", "onselect", NULL}, d_selection_install},
    /* 0f's P3a: the controls' reflections and state, members of the
     * interfaces row's control prototypes and none of window's. */
    {(const char *const[]){NULL}, d_controls_install},
    /* 0f's P6a: the element kinds whose members are reflections, members
     * of the interfaces row's prototypes and none of window's. */
    {(const char *const[]){NULL}, d_elements_install},
    /* 0f's P6b: the tables' tree verbs and collections, and a map's
     * areas, over the interfaces row's HTMLCollection. */
    {(const char *const[]){NULL}, d_tables_install},
    /* Node's comparisons, members of Node's and Attr's prototypes and none
     * of window's. */
    {(const char *const[]){NULL}, d_compare_install},
    /* elementFromPoint and elementsFromPoint (hit.c): members of Document's
     * prototype, and ShadowRoot's with shadow trees, none of window's. */
    {(const char *const[]){NULL}, d_hit_install},
    /* 0f's P3b: a form's controls collection and RadioNodeList, over the
     * interfaces row's HTMLCollection and NodeList; and the form's,
     * label's, fieldset's, legend's and output's own members. */
    {(const char *const[]){"HTMLFormControlsCollection", "RadioNodeList", NULL}, d_form_collections_install},
    {(const char *const[]){NULL}, d_forms_install},
    /* 0f's P4: constraint validation, members of the interfaces row's
     * control and form prototypes, and ValidityState and oninvalid. */
    {(const char *const[]){"ValidityState", "oninvalid", NULL}, d_validity_install},
    /* The page's style sheets: StyleSheetList, StyleSheet and
     * CSSStyleSheet, document.styleSheets, and a link's and a style's
     * `sheet` (sheets.c), after the interfaces row's HTMLStyleElement. */
    {(const char *const[]){"StyleSheetList", "StyleSheet", "CSSStyleSheet", NULL}, d_sheets_install},
    /* A sheet's rules: cssRules, insertRule and deleteRule on the sheets
     * row's CSSStyleSheet.prototype, CSSRuleList, CSSRule and a rule's
     * interfaces (rules.c). */
    {(const char *const[]){"CSSRule", "CSSRuleList", "CSSStyleRule", "CSSImportRule", "CSSMediaRule",
                           "CSSFontFaceRule", "CSSKeyframesRule", "CSSSupportsRule", "CSSLayerBlockRule",
                           "CSSLayerStatementRule", NULL},
     d_rules_install},
    /* The CSS namespace: CSS.escape and CSS.supports (css.c). */
    {(const char *const[]){"CSS", NULL}, d_css_install},
    /* Import maps: HTMLScriptElement.supports, a member of the interfaces
     * row's HTMLScriptElement and none of window's (as P1-Da's row). */
    {(const char *const[]){NULL}, d_import_map_install},
    /* 0f's P8: the UI event interfaces, which inherit Event. */
    {(const char *const[]){"UIEvent", "MouseEvent", "KeyboardEvent", "FocusEvent", "InputEvent", "CompositionEvent",
                           "SubmitEvent", "PointerEvent", "WheelEvent", NULL},
     d_ui_events_install},
    {(const char *const[]){"onpointerdown", "onpointerup", "onpointermove", "onpointerover", "onpointerout",
        "onpointerenter", "onpointerleave", "onpointercancel", "ongotpointercapture", "onlostpointercapture",
        "onmouseenter", "onmouseleave", "onauxclick", NULL}, d_pointer_install},
    /* MEMBERS.md's slice 3: window's handlers for the uncounted types
     * (event.c's kUncounted), whose events no feature of yonder's raises
     * but a script's, or whose feature has no row. event.c installs them,
     * so the row lists them and installs nothing. */
    {(const char *const[]){"onbeforeinput", "onbeforematch", "onbeforetoggle", "oncancel", "onclose", "oncommand",
        "oncontentvisibilityautostatechange", "oncontextlost", "oncontextmenu", "oncontextrestored", "oncuechange",
        "ondblclick", "ondrag", "ondragend", "ondragenter", "ondragleave", "ondragover", "ondragstart", "ondrop",
        "onformdata", "onscrollend", "onsecuritypolicyviolation", "onselectstart", "onselectionchange",
        "ontoggle", "onwheel", "onpointerrawupdate", "onafterprint", "onbeforeprint", "onbeforeunload", "onpagehide",
        "onpageshow", "onstorage", "onunload", "ongamepadconnected", "ongamepaddisconnected", "onpagereveal",
        "onpageswap", "ondevicemotion", "ondeviceorientation", NULL}, NULL},
    /* The members other browsers have (members.c, MEMBERS.md): members of
     * the interfaces row's prototypes, of the SVG interfaces', of the UI
     * event row's MouseEvent and of ShadowRoot's, none of window's. After
     * the UI event row, which makes MouseEvent's prototype, and before
     * custom elements' row, whose [CEReactions] wrappers take the setters
     * as they stand. */
    {(const char *const[]){NULL}, d_members_install},
    /* 0f's P1b: last, since every interface whose prototype inherits
     * EventTarget.prototype is made to inherit EventTarget. */
    {(const char *const[]){"EventTarget", "Window", NULL}, d_targets_install},
    /* MutationObserver and MutationRecord (CUSTOM_ELEMENTS.md, the third
     * cut), fed by the document's listener the custom elements row installs. */
    {(const char *const[]){"MutationObserver", "MutationRecord", NULL}, d_observers_install},
    /* Custom elements (CUSTOM_ELEMENTS.md): the registry, the document's
     * listener, and the [CEReactions] wrappers, which is why it is last: it
     * wraps the members the rows before it made. The interfaces row's
     * HTMLElement is its constructor. */
    {(const char *const[]){"customElements", "CustomElementRegistry", NULL}, d_custom_install},
};

int d_modern_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    if (!dom->options.modern) return 0;
    /* A row that leaves an exception pending failed, whatever it answered:
     * the engine's function constructors define `length` and `name`
     * without saying when that ran out of memory. */
    for (size_t i = 0; i < sizeof(kModern) / sizeof(kModern[0]); i++) {
        /* Shadow trees' surface has a switch of its own beside this one
         * (options.shadow_trees, shadow.c) and inherits the interfaces
         * row's interfaces. It goes in before custom elements' row, whose
         * [CEReactions] wrappers take the members as they stand when it
         * runs: Element's slot, a slot's name and a root's innerHTML are
         * among them. */
        if (kModern[i].install == d_custom_install && dom->options.shadow_trees &&
            (d_shadow_install(dom, ctx, global) < 0 || JS_HasException(ctx)))
            return -1;
        /* DOM Range has its switch too (options.ranges, range.c). */
        if (kModern[i].install == d_custom_install && dom->options.ranges &&
            (d_ranges_install(dom, ctx, global) < 0 || JS_HasException(ctx)))
            return -1;
        if (kModern[i].install != NULL && (kModern[i].install(dom, ctx, global) < 0 || JS_HasException(ctx)))
            return -1;
    }
    if (dom->web_audio.reserve_samples &&
        (d_audio_buffer_install(dom, ctx, global) < 0 || JS_HasException(ctx))) return -1;
    if (dom->web_audio.reserve_samples && (d_audio_context_install(dom, ctx, global) < 0 || JS_HasException(ctx))) return -1;
    return 0;
}

const char *d_modern_name(size_t index)
{
    for (size_t i = 0; i < sizeof(kModern) / sizeof(kModern[0]); i++)
        for (const char *const *name = kModern[i].names; *name != NULL; name++)
            if (index-- == 0) return *name;
    return NULL;
}
