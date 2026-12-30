# Customize the staged host without modifying the pinned SDK templates.
set(host "${WEB_DIR}/scripts/IPlugWasmHostControls.js")
file(READ "${host}" original)
set(updated "${original}")
if(NOT updated MATCHES "this[.]startBtn[.]textContent = 'Stop Audio'")
    foreach(label "Start Audio" "Stop Audio")
        set(line "this.startBtn.title = '${label}';")
        if(NOT updated MATCHES "this[.]startBtn[.]title = '${label}'")
            message(FATAL_ERROR "The staged iPlug2 host no longer sets the ${label} title")
        endif()
        string(REPLACE "${line}" "${line}\n      this.startBtn.textContent = '${label}';" updated "${updated}")
    endforeach()
    string(REPLACE "aria-pressed=\"false\">&#9211;</button>" "aria-pressed=\"false\">Start Audio</button>" updated "${updated}")
    if(NOT updated MATCHES ">Start Audio</button>")
        message(FATAL_ERROR "The staged iPlug2 host audio button markup has changed")
    endif()
    file(WRITE "${host}" "${updated}")
endif()

set(index "${WEB_DIR}/index.html")
file(READ "${index}" html)
set(original_html "${html}")
if(NOT html MATCHES "synth1xInstallWebHost\\(hostControls\\)")
    string(REPLACE "  <script src=\"scripts/Synth1X-bank.js\"></script>\n" "" html "${html}")
    string(REPLACE "</body>" "  <script src=\"scripts/Synth1X-bank.js\"></script>\n  <script>synth1xInstallWebHost(hostControls);</script>\n</body>" html "${html}")
endif()
if(NOT html MATCHES "styles/Synth1X-bank.css")
    string(REPLACE "</head>" "  <link href=\"styles/Synth1X-bank.css\" rel=\"stylesheet\">\n</head>" html "${html}")
endif()
if(NOT html STREQUAL original_html)
    file(WRITE "${index}" "${html}")
endif()

set(styles "${WEB_DIR}/styles/style.css")
file(READ "${styles}" css)
if(NOT css MATCHES "Synth1X audio button label")
    file(APPEND "${styles}" [=[

/* Synth1X audio button label */
#startBtn.power-btn {
  width: auto;
  min-width: 7.5em;
  padding: 0 10px;
  border-radius: 6px;
  flex-shrink: 0;
  white-space: nowrap;
  font-size: 13px;
}
]=])
endif()