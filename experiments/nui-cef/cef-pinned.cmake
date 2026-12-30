# Upstream stable Windows x64 minimal SDK, verified against the official index:
# https://cef-builds.spotifycdn.com/index.json
# Published SHA-1: 2b5634cb982bdac9463a161e009240fcb2601726
set(preview_cef_archive "cef_binary_158.0.7+g8900448+chromium-158.0.8127.108_windows64_minimal.tar.bz2")
set(preview_cef_sha256 "023833365c59078555fc083642083dfdd047213bc91f2fbf54074089bfc3e9af")
string(REPLACE "+" "%2B" preview_cef_url_name "${preview_cef_archive}")
set(preview_cef_url "https://cef-builds.spotifycdn.com/${preview_cef_url_name}")
