#pragma once

enum Command {
    HELP,
    CMD,
    UPLOAD,
    DOWNLOAD,
    SCREENSHOT,
    SUICIDE,
    KILL        // Lab-safe: terminate client process only; never delete files
};
