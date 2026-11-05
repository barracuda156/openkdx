# KDX command IDs

Decoded from the command-name switch (used for the Connection Monitor log) in KDXServer 1.620 and KDXClient beta5 (Linux).

| id (dec) | id (hex) | server name | client name |
|---|---|---|---|
| 0 | 0x0 | None | None |
| 100 | 0x64 | Set Identity | Set Identity |
| 101 | 0x65 | User List | User List |
| 102 | 0x66 | User Changed | User Changed |
| 103 | 0x67 | User Joined | User Joined |
| 104 | 0x68 | User Departed | User Departed |
| 105 | 0x69 | Server Info | Server Info |
| 106 | 0x6a | Server Icon | Server Icon |
| 107 | 0x6b | Server Greeting | Server Greeting |
| 108 | 0x6c | Ping | Ping |
| 109 | 0x6d | Pong | Pong |
| 110 | 0x6e | Set Mini User Icon | Set Mini User Icon |
| 111 | 0x6f | Mini User Icon Changed | Mini User Icon Changed |
| 113 | 0x71 | Get Extra Server Info | Get Extra Server Info |
| 114 | 0x72 | Extra Server Info | Extra Server Info |
| 115 | 0x73 | Get My Address | Get My Address |
| 116 | 0x74 | Your Address | Your Address |
| 117 | 0x75 | SKPK | SKPK |
| 140 | 0x8c | Open Connection Monitor | Open Connection Monitor |
| 141 | 0x8d | Close Connection Monitor | Close Connection Monitor |
| 142 | 0x8e | Get Connection Monitor Info | Get Connection Monitor Info |
| 143 | 0x8f | Connection Monitor Info | Connection Monitor Info |
| 150 | 0x96 | Disconnect User | Disconnect User |
| 151 | 0x97 | Disconnect Message | Disconnect Message |
| 152 | 0x98 | Get User Info | Get User Info |
| 153 | 0x99 | User Info | User Info |
| 154 | 0x9a | Send Broadcast Message | Send Broadcast Message |
| 155 | 0x9b | Rcv Broadcast Message | Rcv Broadcast Message |
| 170 | 0xaa | Get Server Settings | Get Server Settings |
| 171 | 0xab | Server Settings Info | Server Settings Info |
| 172 | 0xac | Set Server Settings | Set Server Settings |
| 173 | 0xad | Set Server Settings Done | Set Server Settings Done |
| 174 | 0xae | Shutdown Server | Shutdown Server |
| 175 | 0xaf | Upgrade Server Software | Upgrade Server Software |
| 180 | 0xb4 | Server History Join | Server History Join |
| 181 | 0xb5 | Server History Join (R) | Server History Join (R) |
| 182 | 0xb6 | Server History Leave | Server History Leave |
| 183 | 0xb7 | Server History Added | Server History Added |
| 184 | 0xb8 | Login | Login |
| 185 | 0xb9 | Disconnected | Disconnected |
| 186 | 0xba | Abort File Download | Abort File Download |
| 187 | 0xbb | Abort File Upload | Abort File Upload |
| 188 | 0xbc | Finished File Download | Finished File Download |
| 189 | 0xbd | Finished File Upload | Finished File Upload |
| 190 | 0xbe | Server Started | Server Started |
| 191 | 0xbf | Login Failed | Login Failed |
| 200 | 0xc8 | Create Private Chat | Create Private Chat |
| 201 | 0xc9 | Delete Chat | Delete Chat |
| 202 | 0xca | Join Chat | Join Chat |
| 203 | 0xcb | Chat Window Info | Chat Window Info |
| 204 | 0xcc | Leave Chat | Leave Chat |
| 205 | 0xcd | Chat User Joined | Chat User Joined |
| 206 | 0xce | Chat User Departed | Chat User Departed |
| 207 | 0xcf | Send Chat Text | Send Chat Text |
| 208 | 0xd0 | Receive Chat Text | Receive Chat Text |
| 209 | 0xd1 | Set Chat Topic | Set Chat Topic |
| 210 | 0xd2 | Chat Topic Changed | Chat Topic Changed |
| 211 | 0xd3 | Chat Invite | Chat Invite |
| 212 | 0xd4 | Chat Invitation | Chat Invitation |
| 213 | 0xd5 | Must Join Chat | Must Join Chat |
| 214 | 0xd6 | Get Chat List | Get Chat List |
| 215 | 0xd7 | Chat List | Chat List |
| 216 | 0xd8 | Create Private Chat (R) | Create Private Chat (R) |
| 217 | 0xd9 | Create Chat | Create Chat |
| 218 | 0xda | Get Chat | Get Chat |
| 219 | 0xdb | Chat Info | Chat Info |
| 220 | 0xdc | Set Chat | Set Chat |
| 221 | 0xdd | Chat Deleted | Chat Deleted |
| 222 | 0xde | Get Chat DCC Addresses | Get Chat DCC Addresses |
| 223 | 0xdf | Chat DCC Addresses | Chat DCC Addresses |
| 300 | 0x12c | Send Private Message | Send Private Message |
| 301 | 0x12d | Incoming Private Message | Incoming Private Message |
| 400 | 0x190 | Get File List | Get File List |
| 401 | 0x191 | File List | File List |
| 402 | 0x192 | Create Folder | Create Folder |
| 403 | 0x193 | Create Alias | Create Alias |
| 404 | 0x194 | Delete File/Folder | Delete File/Folder |
| 405 | 0x195 | Move To Trash | Move To Trash |
| 406 | 0x196 | Rename File/Folder | Rename File/Folder |
| 407 | 0x197 | Move File/Folder | Move File/Folder |
| 408 | 0x198 | Copy File/Folder | Copy File/Folder |
| 409 | 0x199 | Get File/Folder Info | Get File/Folder Info |
| 410 | 0x19a | File/Folder Info | File/Folder Info |
| 411 | 0x19b | Set File/Folder Info | Set File/Folder Info |
| 412 | 0x19c | Download File | Download File |
| 413 | 0x19d | Download File (R) | Download File (R) |
| 414 | 0x19e | Download File (D) | Download File (D) |
| 415 | 0x19f | Upload File | Upload File |
| 416 | 0x1a0 | Upload File (R) | Upload File (R) |
| 417 | 0x1a1 | Upload File (D) | Upload File (D) |
| 418 | 0x1a2 | Upload File (C) | Upload File (C) |
| 419 | 0x1a3 | Notify Speed Limit | Notify Speed Limit |
| 420 | 0x1a4 | Launch File | Launch File |
| 421 | 0x1a5 | Empty Trash | Empty Trash |
| 422 | 0x1a6 | Volume Info | Volume Info |
| 423 | 0x1a7 | Set Volume Info | Set Volume Info |
| 450 | 0x1c2 | Generate Catalog | Generate Catalog |
| 451 | 0x1c3 | Generate Catalog (S) | Generate Catalog (S) |
| 452 | 0x1c4 | File Search | File Search |
| 453 | 0x1c5 | File Search (R) | File Search (R) |
| 502 | 0x1f6 | Get Account Class | Get Account Class |
| 503 | 0x1f7 | Account Class Info | Account Class Info |
| 504 | 0x1f8 | Set Account Class | Set Account Class |
| 505 | 0x1f9 | Get Account Class List | Get Account Class List |
| 506 | 0x1fa | Account Class List | Account Class List |
| 507 | 0x1fb | Create Account | Create Account |
| 508 | 0x1fc | Delete Account | Delete Account |
| 509 | 0x1fd | Get Account | Get Account |
| 510 | 0x1fe | Account Info | Account Info |
| 511 | 0x1ff | Set Account | Set Account |
| 512 | 0x200 | Get Account List | Get Account List |
| 513 | 0x201 | Account List | Account List |
| 514 | 0x202 | Account Changed | Account Changed |
| 515 | 0x203 | Account Deleted | Account Deleted |
| 550 | 0x226 | Change Own Password | Change Own Password |
| 551 | 0x227 | Change Own Password Done | Change Own Password Done |
| 600 | 0x258 | Create Newsgroup | Create Newsgroup |
| 601 | 0x259 | Delete Newsgroup | Delete Newsgroup |
| 602 | 0x25a | Get Newsgroup | Get Newsgroup |
| 603 | 0x25b | Newsgroup Info | Newsgroup Info |
| 604 | 0x25c | Set Newsgroup | Set Newsgroup |
| 605 | 0x25d | Get Newsgroup List | Get Newsgroup List |
| 606 | 0x25e | Newsgroup List | Newsgroup List |
| 607 | 0x25f | Get News Messages | Get News Messages |
| 608 | 0x260 | News Messages | News Messages |
| 609 | 0x261 | Get News Message | Get News Message |
| 610 | 0x262 | News Message | News Message |
| 611 | 0x263 | Post News Message | Post News Message |
| 612 | 0x264 | Delete News Message | Delete News Message |
| 613 | 0x265 | News Message Posted | News Message Posted |
| 614 | 0x266 | News Message Deleted | News Message Deleted |
| 700 | 0x2bc | Get Tracker Group List | Get Tracker Group List |
| 701 | 0x2bd | Tracker Group List | Tracker Group List |
| 702 | 0x2be | Get Tracker Server List | Get Tracker Server List |
| 703 | 0x2bf | Tracker Server List | Tracker Server List |
| 710 | 0x2c6 | Get TrackerServ Settings | Get TrackerServ Settings |
| 711 | 0x2c7 | TrackerServ Settings Info | TrackerServ Settings Info |
| 712 | 0x2c8 | Set TrackerServ Settings | Set TrackerServ Settings |
| 713 | 0x2c9 | Set TrackerServ Settings Done | Set TrackerServ Settings Done |
| 720 | 0x2d0 | Get TrackerServ Statistics | Get TrackerServ Statistics |
| 721 | 0x2d1 | TrackerServ Statistics | TrackerServ Statistics |
| 800 | 0x320 | Open Process Monitor | Open Process Monitor |
| 801 | 0x321 | Close Process Monitor | Close Process Monitor |
| 802 | 0x322 | Get Process List | Get Process List |
| 803 | 0x323 | Process List | Process List |
| 804 | 0x324 | Exit/Terminate Process | Exit/Terminate Process |
| 900 | 0x384 | Open View Display | Open View Display |
| 901 | 0x385 | Close View Display | Close View Display |
| 902 | 0x386 | View Display Params | View Display Params |
| 903 | 0x387 | View Display Update | View Display Update |
| 904 | 0x388 | View Display Mouse | View Display Mouse |
| 905 | 0x389 | View Display Keyboard | View Display Keyboard |
| 1000 | 0x3e8 | Start Voice | Start Voice |
| 1001 | 0x3e9 | Start Voice (R) | Start Voice (R) |
| 1002 | 0x3ea | Set Voice Format | Set Voice Format |
| 1003 | 0x3eb | Voice Data | Voice Data |
| 1100 | 0x44c | Create Folder Access | Create Folder Access |
| 1101 | 0x44d | Delete Folder Access | Delete Folder Access |
| 1102 | 0x44e | Folder Access Deleted | Folder Access Deleted |
| 1103 | 0x44f | Get Folder Access | Get Folder Access |
| 1104 | 0x450 | Folder Access Info | Folder Access Info |
| 1105 | 0x451 | Set Folder Access | Set Folder Access |
| 1106 | 0x452 | Get Folder Access List | Get Folder Access List |
| 1107 | 0x453 | Folder Access List | Folder Access List |
