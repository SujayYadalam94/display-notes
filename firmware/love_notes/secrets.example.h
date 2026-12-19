// secrets.example.h
//
// 1. Copy this file and name the copy  secrets.h  (same folder).
// 2. Fill in the values below.
// 3. Never commit secrets.h. It is listed in .gitignore.

#pragma once

// The Wi-Fi network at the place where the panel will live (2.4 GHz only;
// the ESP32-C3 cannot join 5 GHz networks).
#define WIFI_SSID "her-wifi-name"
#define WIFI_PASSWORD "her-wifi-password"

// The GitHub repo that holds display/message.bin and display/meta.json.
#define GITHUB_OWNER "your-github-username"
#define GITHUB_REPO "display-notes-data"
#define GITHUB_BRANCH "main"

// Only needed when the repo is private (REPO_IS_PRIVATE = 1 in love_notes.ino).
// Use a fine-grained token limited to that one repo with "Contents: Read-only".
// Leave it as "" for a public repo.
#define GITHUB_TOKEN "github_pat_xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"
