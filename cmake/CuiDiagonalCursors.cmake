# Extend CED's pinned CUI in the build directory so the submodule stays intact.
function(ced_prepare_cui source output_variable)
    set(output "${CMAKE_CURRENT_BINARY_DIR}/ced-cui")
    file(GLOB_RECURSE files CONFIGURE_DEPENDS RELATIVE "${source}"
        "${source}/assets/*" "${source}/cmake/*" "${source}/include/*"
        "${source}/src/*" "${source}/third_party/*")
    list(APPEND files CMakeLists.txt LICENSE)
    foreach(path IN LISTS files)
        if(NOT path MATCHES "^(include/cui/cui\\.h|src/platform/cui_app_(win32\\.c|x11\\.c|cocoa\\.m|sdl2\\.c|glfw\\.c))$")
            configure_file("${source}/${path}" "${output}/${path}" COPYONLY)
        endif()
    endforeach()

    ced_cui_replace("include/cui/cui.h"
        "CUI_CURSOR_NOT_ALLOWED, CUI_CURSOR_COUNT"
        "CUI_CURSOR_NOT_ALLOWED, CUI_CURSOR_RESIZE_NWSE, CUI_CURSOR_RESIZE_NESW, CUI_CURSOR_COUNT")
    ced_cui_replace("src/platform/cui_app_win32.c"
        "(LPCWSTR)IDC_SIZEALL, (LPCWSTR)IDC_NO }"
        "(LPCWSTR)IDC_SIZEALL, (LPCWSTR)IDC_NO, (LPCWSTR)IDC_SIZENWSE, (LPCWSTR)IDC_SIZENESW }")
    ced_cui_replace("src/platform/cui_app_x11.c"
        "XC_fleur, XC_X_cursor }"
        "XC_fleur, XC_X_cursor, XC_top_left_corner, XC_top_right_corner }")
    ced_cui_replace("src/platform/cui_app_sdl2.c"
        "SDL_SYSTEM_CURSOR_SIZEALL, SDL_SYSTEM_CURSOR_NO }"
        "SDL_SYSTEM_CURSOR_SIZEALL, SDL_SYSTEM_CURSOR_NO, SDL_SYSTEM_CURSOR_SIZENWSE, SDL_SYSTEM_CURSOR_SIZENESW }")
    ced_cui_replace("src/platform/cui_app_glfw.c"
        "for (int i = 0; i < CUI_CURSOR_COUNT; i++) g->cursors[i] = glfwCreateStandardCursor(shapes[i]);"
        [=[for (int i = 0; i < CUI_CURSOR_RESIZE_NWSE; i++) g->cursors[i] = glfwCreateStandardCursor(shapes[i]);
#ifdef GLFW_RESIZE_NWSE_CURSOR
    g->cursors[CUI_CURSOR_RESIZE_NWSE] = glfwCreateStandardCursor(GLFW_RESIZE_NWSE_CURSOR);
    g->cursors[CUI_CURSOR_RESIZE_NESW] = glfwCreateStandardCursor(GLFW_RESIZE_NESW_CURSOR);
#endif
    for (int i = CUI_CURSOR_RESIZE_NWSE; i <= CUI_CURSOR_RESIZE_NESW; i++) {
        if (g->cursors[i]) continue;
        unsigned char pixels[17 * 17 * 4] = {0};
        for (int y = 0; y < 17; y++) {
            for (int x = 0; x < 17; x++) {
                int column = i == CUI_CURSOR_RESIZE_NWSE ? x : 16 - x;
                int lo = column < y ? column : y, hi = column > y ? column : y;
                if (lo < 2 || hi > 14) continue;
                bool tip = (lo <= 3 && hi <= 8) || (hi >= 13 && lo >= 8);
                if (!tip && hi - lo > 1) continue;
                unsigned char *pixel = pixels + (y * 17 + x) * 4;
                pixel[0] = pixel[1] = pixel[2] = lo == hi ? 0 : 255;
                pixel[3] = 255;
            }
        }
        GLFWimage image = {17, 17, pixels};
        g->cursors[i] = glfwCreateCursor(&image, 8, 8);
    }]=])
    ced_cui_replace("src/platform/cui_app_cocoa.m"
        "case CUI_CURSOR_RESIZE_NS: cur = [NSCursor resizeUpDownCursor]; break;"
        [=[case CUI_CURSOR_RESIZE_NS: cur = [NSCursor resizeUpDownCursor]; break;
    case CUI_CURSOR_RESIZE_NWSE:
    case CUI_CURSOR_RESIZE_NESW: {
        bool descending = c == CUI_CURSOR_RESIZE_NWSE;
#if __MAC_OS_X_VERSION_MAX_ALLOWED >= 150000
        if (@available(macOS 15.0, *)) {
            cur = [NSCursor frameResizeCursorFromPosition:descending ? NSCursorFrameResizePositionTopLeft
                                                                     : NSCursorFrameResizePositionTopRight
                                             inDirections:NSCursorFrameResizeDirectionsAll];
            break;
        }
#endif
        static NSCursor *diagonal[2];
        if (!diagonal[descending]) {
            NSImage *image = [NSImage imageWithSize:NSMakeSize(18, 18) flipped:NO drawingHandler:^BOOL(NSRect rect) {
                (void)rect;
                CGFloat y1 = descending ? 14 : 4, y2 = descending ? 4 : 14;
                CGFloat step = descending ? -5 : 5;
                NSBezierPath *arrows = [NSBezierPath bezierPath];
                [arrows moveToPoint:NSMakePoint(4, y1)];
                [arrows lineToPoint:NSMakePoint(14, y2)];
                [arrows moveToPoint:NSMakePoint(4, y1 + step)];
                [arrows lineToPoint:NSMakePoint(4, y1)];
                [arrows lineToPoint:NSMakePoint(9, y1)];
                [arrows moveToPoint:NSMakePoint(9, y2)];
                [arrows lineToPoint:NSMakePoint(14, y2)];
                [arrows lineToPoint:NSMakePoint(14, y2 - step)];
                [[NSColor whiteColor] setStroke];
                arrows.lineWidth = 3;
                [arrows stroke];
                [[NSColor blackColor] setStroke];
                arrows.lineWidth = 1.4;
                [arrows stroke];
                return YES;
            }];
            diagonal[descending] = [[NSCursor alloc] initWithImage:image hotSpot:NSMakePoint(9, 9)];
        }
        cur = diagonal[descending];
        break;
    }]=])
    set(${output_variable} "${output}" PARENT_SCOPE)
endfunction()

function(ced_cui_replace relative before after)
    set(path "${source}/${relative}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    file(READ "${path}" contents)
    string(FIND "${contents}" "${before}" position)
    if(position EQUAL -1)
        message(FATAL_ERROR "The CUI diagonal cursor adapter does not match ${relative}")
    endif()
    string(REPLACE "${before}" "${after}" contents "${contents}")
    file(CONFIGURE OUTPUT "${output}/${relative}" CONTENT "${contents}" @ONLY)
endfunction()
