.pragma library
// Ícones do Zenor (PRD do redesenho, VIS-03): desenho próprio do projeto,
// sem conjunto de terceiros. Cada ícone é uma lista de caminhos SVG numa
// grade de 24×24, desenhados com traço de 2 px (prefixo "f:" = preenchido)
// pelo ZIcon. Mesma licença do Zenor.

function dot(x, y, r) {
    return "f:M" + (x - r) + " " + y + " a" + r + " " + r + " 0 1 0 " + (2 * r) + " 0 a" + r + " " + r
            + " 0 1 0 " + (-2 * r) + " 0 Z"
}
function circle(x, y, r) {
    return "M" + (x - r) + " " + y + " a" + r + " " + r + " 0 1 0 " + (2 * r) + " 0 a" + r + " " + r
            + " 0 1 0 " + (-2 * r) + " 0 Z"
}

var paths = {
    "alert": ["M12 3.5 L21.5 20 H2.5 Z", "M12 10 V14", dot(12, 16.8, 1.1)],
    "arrow-left": ["M19 12 H5", "M11 6 L5 12 L11 18"],
    "broadcast": [circle(12, 12, 2), "M7.5 16.5 a6.4 6.4 0 0 1 0 -9", "M16.5 7.5 a6.4 6.4 0 0 1 0 9",
                  "M4.6 19.4 a10.5 10.5 0 0 1 0 -14.8", "M19.4 4.6 a10.5 10.5 0 0 1 0 14.8"],
    "check": ["M5 12.5 L10 17.5 L19 7"],
    "chevron-down": ["M6 9 L12 15 L18 9"],
    "chevron-right": ["M9 6 L15 12 L9 18"],
    "close": ["M6 6 L18 18", "M18 6 L6 18"],
    "copy": ["M9 9 H20 V20 H9 Z", "M15 9 V4 H4 V15 H9"],
    "download": ["M12 4 V15", "M7.5 10.5 L12 15 L16.5 10.5", "M4 15 V20 H20 V15"],
    "drive": ["M3 13 H21 V19 H3 Z", "M5 13 L7 5 H17 L19 13", "M16.5 16 H17.5"],
    "edit": ["M4 20 L4.6 16.4 L15.5 5.5 L18.5 8.5 L7.6 19.4 Z", "M13.5 7.5 L16.5 10.5"],
    "eye": ["M2.5 12 C5 7 8.5 5 12 5 C15.5 5 19 7 21.5 12 C19 17 15.5 19 12 19 C8.5 19 5 17 2.5 12 Z",
            circle(12, 12, 3)],
    "eye-off": ["M2.5 12 C5 7 8.5 5 12 5 C15.5 5 19 7 21.5 12 C19 17 15.5 19 12 19 C8.5 19 5 17 2.5 12 Z",
                circle(12, 12, 3), "M4 4 L20 20"],
    "file": ["M6 3 H14 L19 8 V21 H6 Z", "M14 3 V8 H19"],
    "fit": ["M4 5 H20 V19 H4 Z", "M8 12 H16", "M10 10 L8 12 L10 14", "M14 10 L16 12 L14 14"],
    "folder": ["M3 6 H9 L11 8 H21 V19 H3 Z"],
    "fullscreen": ["M4 9 V4 H9", "M15 4 H20 V9", "M20 15 V20 H15", "M9 20 H4 V15"],
    "fullscreen-exit": ["M9 4 V9 H4", "M20 9 H15 V4", "M15 20 V15 H20", "M4 15 H9 V20"],
    "gauge": ["M4 17 a8 8 0 1 1 16 0", "M12 17 L16 11", dot(12, 17, 1.4)],
    "help": [circle(12, 12, 9), "M9.5 9.5 C9.5 8 10.6 7 12 7 C13.4 7 14.5 8 14.5 9.4 C14.5 11.4 12 11.6 12 13.8",
             dot(12, 16.8, 1.1)],
    "grid": ["M4 5 H20 V19 H4 Z", "M12 5 V19", "M4 12 H20"],
    "info": [circle(12, 12, 9), "M12 11 V16.5", dot(12, 7.8, 1.1)],
    "key": [circle(7.5, 15.5, 3.5), "M10 13 L19 4", "M16 7 L18.5 9.5", "M13.8 9.2 L15.8 11.2"],
    "keyboard": ["M3 6.5 H21 V17.5 H3 Z", "M6.5 10 H7.5", "M10.5 10 H11.5", "M14.5 10 H15.5", "M18 10 H18",
                 "M8 14 H16"],
    "lock": ["M5.5 11 H18.5 V20.5 H5.5 Z", "M8.5 11 V8 C8.5 5.8 10 4.5 12 4.5 C14 4.5 15.5 5.8 15.5 8 V11"],
    "menu": ["M4 6 H20", "M4 12 H20", "M4 18 H20"],
    "minimize": ["M5 18 H19"],
    "monitor": ["M3 4.5 H21 V16 H3 Z", "M8.5 20 H15.5", "M12 16 V20"],
    "more": [dot(12, 5.5, 1.6), dot(12, 12, 1.6), dot(12, 18.5, 1.6)],
    "pin": ["M9 3.5 H15", "M10 3.5 V9 L7 13 H17 L14 9 V3.5", "M12 13 V21"],
    "pin-off": ["M9 3.5 H15", "M10 3.5 V9 L7 13 H17 L14 9 V3.5", "M12 13 V21", "M4 4 L20 20"],
    "play": ["f:M8 5 L19 12 L8 19 Z"],
    "plus": ["M12 5 V19", "M5 12 H19"],
    "power": ["M12 3 V11", "M7 6 A8 8 0 1 0 17 6"],
    "printer": ["M7 9 V3.5 H17 V9", "M4 9 H20 V17 H4 Z", "M7 14 H17 V20.5 H7 Z"],
    "record": [circle(12, 12, 8.5), dot(12, 12, 4)],
    "refresh": ["M19 12 A7 7 0 1 1 16.95 7.05", "M19 4 V8 H15"],
    "search": [circle(10.5, 10.5, 6.5), "M15.5 15.5 L20.5 20.5"],
    "server": ["M4 4 H20 V10 H4 Z", "M4 14 H20 V20 H4 Z", "M7.5 7 H8.5", "M7.5 17 H8.5"],
    "settings": ["M4 7 H8", "M12 7 H20", circle(10, 7, 2), "M4 17 H12", "M16 17 H20", circle(14, 17, 2)],
    "shield": ["M12 3 L20 6 V12 C20 16.5 16.5 19.5 12 21 C7.5 19.5 4 16.5 4 12 V6 Z"],
    "split-columns": ["M4 5 H20 V19 H4 Z", "M12 5 V19"],
    "split-rows": ["M4 5 H20 V19 H4 Z", "M4 12 H20"],
    "star": ["M12 3 L14.6 8.6 L20.6 9.2 L16 13.3 L17.4 19.3 L12 16.2 L6.6 19.3 L8 13.3 L3.4 9.2 L9.4 8.6 Z"],
    "star-filled": ["f:M12 3 L14.6 8.6 L20.6 9.2 L16 13.3 L17.4 19.3 L12 16.2 L6.6 19.3 L8 13.3 L3.4 9.2 L9.4 8.6 Z"],
    "terminal": ["M4 5 H20 V19 H4 Z", "M7.5 9 L10.5 12 L7.5 15", "M12.5 15 H16.5"],
    "trash": ["M4 7 H20", "M9 7 V4 H15 V7", "M6 7 L7 20 H17 L18 7", "M10 11 V16", "M14 11 V16"],
    "tunnel": ["M3 18 V13 a9 9 0 0 1 18 0 V18", "M8 18 V14 a4 4 0 0 1 8 0 V18", "M2 18 H22"],
    "upload": ["M12 15 V4", "M7.5 8.5 L12 4 L16.5 8.5", "M4 15 V20 H20 V15"],
    "user": [circle(12, 8, 4), "M4.5 20.5 C4.5 16.5 7.8 14 12 14 C16.2 14 19.5 16.5 19.5 20.5"],
    "volume": ["M4 9 H8 L13 5 V19 L8 15 H4 Z", "M16 9.5 C17.3 10.8 17.3 13.2 16 14.5",
               "M18.5 7 C21 9.6 21 14.4 18.5 17"]
}

function has(name) {
    return paths[name] !== undefined
}
