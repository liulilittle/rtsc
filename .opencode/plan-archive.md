# RTSC ��ʷ���μƻ��鵵���� 001�C877��

## 鐩�?
�?REA/Ghidra �?mstsc.exe / mstscax.dll 鐨勯潤鎬佸彇�?+ 瀹樻柟瑙勮寖 [MS-RDPBCGR] 涓哄弻閲嶄緷鎹�?
�?C++ 璺ㄥ钩鍙帮紙Windows 浼樺厛锛孡inux 鍚庣画锛夐噸�?RDP 瀹㈡埛绔€?
## 渚濇嵁鏉ユ簮浼樺厛绾?1. 瀹樻柟瑙勮寖锛堟潈濞侊級锛歔MS-RDPBCGR] / [MS-RDPEGDI] / [MS-RDPELE] / [MS-RDPEUDP] /
   [MS-CSSP] / [MS-NLMP] / T.123 / X.224 / T.125(MCS)
2. 浜岃繘鍒跺彇璇侊紙REA+Ghidra 12.1.4 @ G:\sre锛夛細mstscax.dll 瀹為檯瀹炵幇涓庡父閲忚�?
3. 鐪熷疄鎶撳寘锛坧ktmon + 鏈�?RDP 鏈嶅姟锛夛細绾夸笂瀛楄妭搴忛獙�?
## 闃舵�?

### P0 鐜涓庡熀�?[x]
- [x] 宸ュ叿閾剧洏鐐癸細MSVC 14.44 / CMake 3.31.6 / Ninja 1.12.1 / Python 3.14 / Node 24 /
      Ghidra 12.1.4 + JDK21
- [x] 鐩爣浜岃繘鍒剁洏鐐癸細mstsc.exe 10.0.26100.8875銆乵stscax.dll 9,166,848 B
- [x] REA provider 缁戝�?Ghidra锛圧EA 6.7.0 setup + mcp.rea environment锛沝octor ghidra=healthy�?- [x] 宸ョ▼楠ㄦ灦 + 鍥涜蹇嗘枃浠讹紙CMake/Ninja + verify.ps1�?- [x] TPKT / X.224 / RDP_NEG 缂栬В�?+ 娴佸紡鍒囧抚
- [x] BER 缂栬В鐮佹帴鍏ユ瀯寤哄苟琛ユ祴璇曪紙32 鐢ㄤ緥锛?- [x] MCS/GCC 妯℃澘鍙栬瘉锛坄evidence/mstscax/gcc-ccrq.md`�? `mcs.cpp` 瀹炵幇锛?5 鐢ㄤ緥锛?- 楠岃瘉鏂瑰紡锛歚cmake --build` 闆堕敊璇紱`rtsc_probe --version` 鍙繍琛岋紱`verify.ps1` 鍏ㄧ�?

### P1 杩炴帴鍗忓晢�?[x]
- [x] TPKT锛圱.123锛夌紪瑙ｇ爜
- [x] X.224 CRQ/CCF/DR锛圕lass 0�?- [x] RDP_NEG_REQ/RSP/FAILURE锛堝�?requestedProtocols 浣嶅浘銆乧orrelation info�?- 楠岃瘉鏂瑰紡锛氬崟鍏冩祴璇曪紙鍚堟硶/杈圭�?鐣稿�?瓒呴�?鎴柇锛? 涓庣湡瀹炴湇鍔″櫒浜や�?
  锛坄evidence/handshake-001.md`�?
### P2 MCS �?[x]
- [x] BER/DER 缂栫爜鍣紙GCC 缁撴瀯锛夆€?32 鐢ㄤ�?
- [x] Connect Initial / Connect Response + GCC CCRQ/CCRSP �?35 鐢ㄤ緥锛岄€愬瓧鑺傚尮閰嶅畼鏂瑰悜閲?- [x] Erect Domain / Attach User / Channel Join / Send Data / DPU �?39 鐢ㄤ�?
- [x] Client Info PDU锛圱S_INFO_PACKET�? Security Exchange PDU �?30 鐢ㄤ緥锛?00B 瀹樻柟鍚戦噺寰€�?- [x] 杩炴帴鐘舵€佹満锛圶.224 �?Connect Initial �?Erect �?Attach �?Join �?Client Info锛夆�?26 鐢ㄤ�?
- [x] TPKT 娴佸紡鍒嗗抚锛堝崐鍖?绮樺�?闆堕�?閲嶅悓姝ワ級�?11 鐢ㄤ�?
- 楠岃瘉鏂瑰紡锛歚docs/spec/mcs-connect.md` + `docs/spec/mcs-domain.md` �?17 涓敞瑙?dump 閫愬瓧鑺傚洖�?
### P3 瀹夊叏灞?[~]
- [x] 瀵嗙爜瀛﹀師璇細MD4/MD5/SHA-1/HMAC-MD5/RC4/UTF-16LE �?21 鐢ㄤ緥锛?      RFC 1320/1321/3174/2202 �?[MS-NLMP] 4.2.1/4.2.2 瀹樻柟鍚戦噺鍏ㄥ�?
- [x] 璁稿彲闃舵缁撴瀯灞傦紙LICENSE_PREAMBLE / 8 娑堟�?/ RSA blob / L3 瀵嗛挜娲剧敓�?MAC�?      �?47 鐢ㄤ緥锛屽惈 5 涓畼鏂?dump 閫愬瓧鑺傚洖�?- [x] 璁稿彲鐘舵€佹満 LicensingMachine锛圼MS-RDPELE] 1.3锛夆�?4 鐢ㄤ緥锛屽惈 RSA 鍔犲�?premaster 鐨勭閽ラ獙�?- [~] TLS锛圥ROTOCOL_SSL锛夆�?渚濊禆宸茶В鍐筹細Windows �?SChannel锛堥浂渚濊禆锛屽凡瀹炴祴锛?      - [x] 鏂规瀹氭锛氬弻鍚庣�?+ 鍚庣鏃犲叧鎺ュ彛锛沇indows=SChannel锛孡inux=OpenSSL锛堝悗缁級
      - [x] 鐪熷疄鏈嶅姟�?TLS 1.2 鎻℃墜瀹炴祴锛坄evidence/schannel-probe.txt`�?      - [x] SPKI 瀵煎嚭瀹炴�?294B锛坄evidence/schannel-spki-probe.txt`�?      - [x] 杩涚▼鍐呭洖�?E 绾у疄�?PASS锛坄evidence/tls/loopback_schannel.out.txt`�?      - [x] `TlsTransport` 鎶借薄 + SChannel 鍚庣瀹炵�?+ `tests/test_tls.cpp`
            �?6 tests / 139 checks锛沗verify.ps1 -TlsRedTest` 8 鍙樺紓鍏ㄧ炕绾�?
              ctest 13/13锛沗/W4 /WX` 闆惰鍛婏級
      - [x] TLS1.3 璺緞瀹炴祴锛堝洖鐜绔粎 TLS1.2锛岀エ鎹垎鏀湭瑕嗙洊锛岃 impl-log I1�?            **2026-11-05 �?3 `8883d17` 闂悎鍗忓晢�?*锛氭牴鍥犳槸鏃у紡 `SCHANNEL_CRED` 闈欓粯鎶?            鎻℃墜鍘嬪洖 TLS 1.2锛堟帰閽堝疄娴嬶細鏃у紡鍑嵁鍙岀鎻℃墜瀹㈡埛绔姤 0x80090308锛夈€傚凡杩佺Щ鍒?            `SCH_CREDENTIALS` + `TLS_PARAMETERS`锛孴LS 1.3 鏀逛负鏄惧�?opt-in
            锛坄min_version==0x0304`锛夛紝鏂板 `tls13_loopback_negotiates_1_3` 鏂█鐪熷疄鍗忓�?
            0x0304�?*鏈鐩?*锛歂ewSessionTicket 鍒嗘敮浠嶆棤娴嬭瘯鍙瘉浼紙瑙佹壒83 璁板綍锛夈€?- [~] CredSSP/NTLM锛圥ROTOCOL_HYBRID / HYBRID_EX锛夆�?鏈嶅姟鍣?192.168.1.7 寮哄埗姝よ矾�?      - [x] SHA-256锛坈rypto 搴撴柊澧烇紝FIPS 180-4 鍚戦�?+ 55/56/64 瀛楄妭杈圭晫�?      - [x] TSRequest DER 缂栬В鐮侊紙搂5.1/�?.2/�?.7锛屽惈鏈嶅姟鍣ㄩ潪瑙勮寖 errorCode�?      - [x] NTLM 涓夋秷鎭紙NEGOTIATE 40B / CHALLENGE 56B / AUTHENTICATE 88B锛屄?.1-�?.3�?      - [x] NTLMv2 鍝嶅�?+ MIC + SEAL锛埪?.5/�?.4.3锛屽畼鏂瑰悜�?4.2.2/4.2.3.4/4.2.4.4 鍏ㄥ锛?      - [x] CredSSP 浜旀鐘舵€佹満 + pubKeyAuth v5/v6锛埪?.3/�?.4�?      - [x] TSCredentials锛埪?.5�?      - [x] 绾㈣瘉锛?6 鍙樺紓锛?5 �?/ 1 缂栬瘧鏈熸嫆�?/ 0 婕忥�?
- [x] 鎺ュ�?ConnectMachine锛堟柊澧?rtsc_security锛歋ecurityLayer + ConnectionDriver锛宻cripted TLS 椹卞姩鍏ㄦ祦绋嬫祴璇曞叏缁匡�?
      - [x] 鎺ユ敹鏂瑰悜绛惧悕鏍￠獙锛欳redSSP OpenReceive 鏍￠�?HMAC_MD5 涓庡簭鍒楀彿锛堟祴�?tampered_signature_checksum_is_rejected 涓鸿瘉锛沬mpl-log C5 宸茶繃鏃讹級
      - [ ] 鏁版嵁闈㈢鍚嶏紙TS_SECURITY_HEADER锛屽�?Standard RDP Security 璺緞锛岃涓嬶�?
            **2026-11-05 璐熻�?*锛氱洰鏍?192.168.1.7 �?X.224 闃舵鐩存帴�?RDP_NEG_FAILURE 鎷掔�?
            PROTOCOL_RDP锛坄evidence/real-server-20261105/connect-rdp-run.txt`锛夛紝璇ヨ矾�?            鍦ㄦ湰鐩爣涓婄粨鏋勬€т笉鍙揪銆傞獙璇侀渶鎹㈠厑�?PROTOCOL_RDP 鐨勬湇鍔″櫒鎴栬嚜寤?rtsc_server 鍥炵幆銆?- [~] Standard RDP Security锛圧C4 + 瀵嗛挜浜ゆ崲锛孭ROTOCOL_RDP 鍏煎璺緞�?      - [x] 鍘熷�?RSA 鍘熻�?`RdpRsaEncryptClientRandom`锛圼MS-RDPBCGR] 5.3.4.1锛學indows BCrypt�?            �?2 鐢ㄤ�?/ 271 妫€鏌ワ紝鍚線杩旈獙璇?      - [x] 浼氳瘽瀵嗛挜娲剧敓 `DeriveRdpSessionKeys` + `RdpMacSignature`�?.3.5.1�?            �?FreeRDP 浜ゅ弶鏍稿 + 鐙�?Python 宸�?
      - [x] 鏁版嵁闈?`RdpSecurityContext`锛歊C4 鍙屽悜娴?+ MAC + �?4096 鍖呭瘑閽ユ洿鏂帮�?.3.6/5.3.6.1�?            �?9 鐢ㄤ�?/ 26 妫€鏌ワ紝鍚?9000 鍖呰�?2 娆″瘑閽ユ洿鏂拌竟鐣屽悓姝?      - [ ] Security Exchange PDU 鎺ュ叆杩炴帴娴佺▼锛堢洰鏍囨湇鍔″櫒�?HYBRID_EX锛屾璺緞涓嶈Е鍙戯�?
            **2026-11-05 璐熻�?*锛氬悓涓婏紝PROTOCOL_RDP 琚湇鍔″櫒鎷掔粷锛孲ecurity Exchange 璺緞涓嶈Е鍙戙€?- 楠岃瘉鏂瑰紡锛氫�?192.168.1.7 瀹屾垚鍒?Client Info 鐨勭湡瀹炶繛鎺?  - [x] 瀹炴祴锛堟棤鍑嵁锛夛細X.224 鍗忓�?+ 鐪熷�?TLS 鎻℃墜锛? 杞�?46/51 瀛楄妭锛? CredSSP step 1 鍙戦€佹垚鍔?        锛坄rtsc_connect 192.168.1.7 3389`锛涘け璐ョ偣�?NTLMv2 绌哄嚟鎹姢鏍忥�?
  - [ ] 鎻愪緵鍑嵁鍚庤窇鍒?Client Info锛堟�?5锛岄渶鐢ㄦ埛鎻愪緵璐﹀彿锛?
### P4 鑳藉姏浜ゆ崲涓庢牳蹇冩暟�?[x]
- [x] Client/Server Core Data銆丼ecurity Data銆丯etwork Data銆丆lient Info
- [x] Client Info 鑷姩閲嶈繛 cookie锛歚ConnectMachine::Config::auto_reconnect_cookie`�?8 瀛楄妭锛夊啓鍏ユ墿灞曞潡閾惧熬锛堟壒121锛孧33锛夛紱閲嶈繛娴佺▼璁剧疆璇ュ瓧娈靛緟�?- [x] 鍏变�?PDU 澶达紙TS_SHARECONTROLHEADER / TS_SHAREDATAHEADER / TS_SECURITY_HEADER 涓夋€侊�?
      �?瑙勮�?`docs/spec/share-data.md` 宸插氨缁?- [x] Fast-Path 澶翠笌闀垮害缂栫爜锛坅ction �?2 浣嶃€乴ength1/length2 澶х�? 7 绉嶈緭鍏ヤ簨浠跺昂�?- [x] Demand Active / Confirm Active锛坈apability sets锛夆�?35 鐢ㄤ緥锛屽惈瓒婄晫闃叉姢
- [x] Deactivate All / Font List / Font Map / Synchronize / Control / PersistentKeyList �?19 鐢ㄤ�?
- [x] 浼氳瘽寤虹珛鐘舵€佹満 SessionSetupMachine锛坈apabilities.md �?2 �?S0-S6锛夆�?7 鐢ㄤ�?
      瀹樻�?4.1.12 Demand Active dump 椹卞姩锛汣onfirm Active + 鏈€缁堝寲鎵?+ Font Map 婵€�?+ Deactivate All
- [x] 浼氳瘽寤虹珛鐘舵€佹満 + 璁稿彲鐘舵€佹満鎺ュ�?ConnectionDriver锛堝叏閾捐矾 scripted TLS 娴嬭瘯鍒?active�?- [x] Save Session Info�?.2.10.1.1.1/2/4锛夛細瀹㈡埛绔?LOGON_LONG 浼氳�?ID/�?鐢ㄦ�?+ 鎵╁�?ARC cookie 瑙ｆ瀽锛堟壒115锛孧27锛夛紱active 鍚庤矾鐢憋紙�?18锛孧30锛夛紱鏈嶅姟鍣ㄧ鍙戦€?LOGON_LONG锛堟�?19锛孧31锛夊苟鍦?finalization 鍚庣鍙?ARC cookie锛堟�?20锛孧32锛夛紝瀹㈡埛绔?e2e 鎹曡�?16 瀛楄妭闅忔満鏁帮紱v1 鏈В鐮併€乧ookie 閲嶈繛娑堣垂寰呭�?
### P5 鍥惧舰涓庤緭�?[x]
- [x] FastPath 杈撳叆浜嬩欢缂栫爜锛堥敭�?Unicode/榧犳�?鎵╁睍榧犳爣/鐩稿榧犳爣/Sync/QoE�?      + `EncodeFastPathInputPdu`锛坒pInputHeader + length + 浜嬩欢锛夆€?10 鐢ㄤ�?/ 35 妫€�?- [x] Fast-Path 杈撳嚭瑙ｆ瀽锛圱S_FP_UPDATE_PDU + TS_FP_UPDATE + 浣嶅�?璋冭壊鏉?payload�?      �?7 鐢ㄤ�?/ 32 妫€�?- [x] SlowPath 杈撳嚭瑙ｆ瀽锛圱S_GRAPHICS_UPDATE�?- [x] 浣嶅浘瑙ｇ爜鏈帇缂╄矾�?`DecodeRawBitmap`�?/15/16/24/32 bpp -> RGBA锛涜嚜搴曞悜�?+ 4 瀛楄妭琛岃ˉ榻愶級
      + `BitmapCompressedHeader`锛圱S_CD_HEADER锛夆�?6 鐢ㄤ�?/ 22 妫€�?- [x] 浣嶅浘瑙ｇ爜 Interleaved RLE `DecodeRleBitmap`锛堝叏閮ㄥ帇缂╁簭锛?/15/16/24 bpp锛夆�?6 鐢ㄤ�?
- [x] SlowPath 鍥惧舰鏇存柊 `SlowPathGraphicsUpdate`锛圱S_GRAPHICS_UPDATE锛夆�?3 鐢ㄤ�?
- [x] Surface Commands 鍒嗗�?`ParseSurfaceCommands`锛圱S_SURFCMD锛夆�?5 鐢ㄤ�?
- [x] RDP 6.0 浣嶅浘鍘嬬缉鍒嗗抚锛坄Rdp6FormatHeader` + `DecodeRdp6RleSegments`锛夆�?8 鐢ㄤ�?
- [x] RDP 6.0 浣嶅浘瑙ｇ爜 ARGB 璺�?`DecodeRdp6Bitmap`锛堝钩闈㈢粍�?+ RLE 琛屽樊鍒嗭級�?5 鐢ㄤ�?
- [x] RDP 6.0 AYCoCg->ARGB 鍙樻崲锛堝惈鑹插害瀛愰噰鏍蜂笂閲囨牱锛夆€?3 鐢ㄤ�?
- [x] NSCodec 鍘嬬缉浣嶅浘娴佸�?+ RLE 瑙ｇ爜锛坄NscHeader` + `NscRleDecode`锛夆�?6 鐢ㄤ�?
- [x] NSCodec 瑙ｇ�?`NscDecodeBitmap`锛堣壊褰╂仮�?+ 骞抽潰缁勮 + 瀛愰噰鏍凤級�?4 鐢ㄤ�?
- [x] Cache Bitmap Rev2 缁樺埗搴?+ 鍙橀暱鏁存暟缂栫爜锛坄orders.h/.cpp`锛夆�?6 鐢ㄤ�?
- [x] Cache Bitmap Rev2 缁樺埗搴?+ 鍙橀暱鏁存暟缂栫爜锛坄orders.h/.cpp`锛夆�?6 鐢ㄤ�?
- [x] 铏氭嫙閫氶亾 PDU 鍒嗗�?`ChannelPduHeader` + `ChannelReassembler` + `FragmentChannelMessage`
      �?7 鐢ㄤ�?/ 47 妫€�?- [x] cliprdr 鍓创鏉块€氶亾缁撴瀯灞傦紙CLIPRDR_HEADER + Format List + Data Request/Response锛夆�?7 鐢ㄤ�?
- [x] drdynvc 鍔ㄦ€佽櫄鎷熼€氶亾缁撴瀯灞傦紙DYNVC_HEADER + 鍙橀�?ChannelId + 9 鍛戒护锛夆€?7 鐢ㄤ�?
- [x] rdpdr 璁惧閲嶅畾鍚戦€氶亾缁撴瀯灞傦紙RDPDR_HEADER + Server Announce + 11 PAKID锛夆�?5 鐢ㄤ�?
- [x] rdpsnd 闊抽閫氶亾缁撴瀯灞傦紙SNDPROLOG + 13 SNDC_* + Wave2锛夆�?6 鐢ㄤ�?
- [x] Cache Bitmap Rev2 缁樺埗搴?+ 鍙橀暱鏁存暟缂栫爜锛坄orders.h/.cpp`锛夆�?6 鐢ㄤ�?
- 楠岃瘉鏂瑰紡锛氫笌鐪熷疄 Windows 浼氳瘽閫愬抚姣斿�?

### P6 骞冲彴鎶借薄�?Linux [x]
- [x] POSIX 闃诲�?TCP transport锛坄src/net/posix_transport.cpp`�? CMake 骞冲彴鍒嗘敮
- [x] Linux 鏋勫缓闂ㄧ閫氳繃锛坄scripts/linux-build-gate.sh`�?2/32 娴嬭瘯锛岄浂璀﹀憡锛?- [x] Linux TLS 鍚庣�?OpenSSL 3.x锛坄src/net/tls_openssl.cpp`锛孯TSC_TLS_OPENSSL 閫夐」锛夆€?4 鐢ㄤ�?
      锛圵indows 33/33锛汱inux 榛樿�?32/32锛汱inux+OpenSSL 33/33�?- [x] UI 琛ㄩ�?+ 绐楀彛鎶借薄锛坄rtsc_ui`锛歋urface + Window + headless 鍚庣锛夆€?5 鐢ㄤ�?
- [x] Win32 绐楀彛鍚庣锛坄src/ui/window_win32.cpp`锛夆�?1 鐢ㄤ�?
- [x] 鍥惧舰鍚堟垚绠＄�?`rtsc_client`锛坧roto 瑙ｇ�?-> ui::Surface锛屾�?flags+bpp 閫夎В鐮佸櫒锛夆€?5 鐢ㄤ�?
- [x] X11 绐楀彛鍚庣锛坄src/ui/window_x11.cpp`锛孯TSC_UI_X11 閫夐」锛夆€?WSL 瀹炴祴鐪熷疄鍒涘缓绐楀�?
- [x] Wayland 绐楀彛鍚庣锛坄src/ui/window_wayland.cpp`锛孯TSC_UI_WAYLAND 閫夐」锛夆€?鍥涢厤缃叏�?      锛圵indows 35/35锛汱inux 榛樿�?34/34锛汱inux+X11 34/34锛汱inux+Wayland 34/34�?
## 姣忛樁娈甸獙鏀?- 鍗曞�?闆嗘垚娴嬭瘯鍏ㄧ豢锛�? 缂栬瘧闆堕敊璇浂璀﹀�?
- 姣忔潯鍗忚瀛楁鍧囨爣娉ㄦ潵婧愶紙瑙勮寖绔犺妭 �?REA Evidence ID�?- 鐪熷疄鏈嶅姟鍣ㄤ氦浜掗獙璇侊紙鏈�?TermService 鎴栧閮ㄤ富鏈猴�?

- [x] P7 绔埌绔泦鎴愶細`Client`锛坉river+graphics+input锛夈€乣rtsc_gui` 宸ュ叿銆?      `test_client.cpp`鈥斺€擶indows 36/36锛孡inux 闂ㄧ�?35/35
- [x] 鐪熸満鑱旇皟鍒?active session锛堥渶鐢ㄦ埛鎻愪緵鍑嵁锛涙棤鍑嵁姝�?CredSSP/NTLM�?      2026-11-05 瀹炴祴锛歚rtsc_connect --tls-insecure` EXIT=0锛圕lient Info PDU sent锛夛�?
      `rtsc_gui --tls-insecure --seconds 12` EXIT=0�?280x1024 琛ㄩ�?1299466/1310720 闈為粦锛?9.14%锛夈�?      826 鑹层€乥it-exact 1:1�?242880 瀛楄妭锛夈€傝瘉�?`evidence/real-server-20261105/`�?- [ ] 鐪熷疄鏈嶅姟鍣ㄦ姄鍖呮瘮�?RDP6/NSCodec 瑙ｇ爜锛堝綋鍓嶄粎鑷€犳祦楠岃瘉锛?      �?026-11-05 宸茬‘璁や綅鍥捐矾寰勭湡瀹炲彲鐢細`gui-run.txt:28` bit-exact 1:1锛涙姄鍖呴€愬抚姣斿浠嶆湭鍋氾�?

- [x] 闂ㄧ鐩綍绱Н锛堢敳绗?鐐癸級锛歚scripts/linux-build-gate.sh` 鍞竴鍖栧悗 `.tmp/linux-gate.<pid>` 鏃犵晫绱Н銆?      宸蹭慨锛歚cleanup()`鈫抈rotate_logs()`锛堜繚鐣欐渶�?5 涓€佷笉鍒犵洰褰曪�? `trap cleanup EXIT`锛沗BUILD_DIR` 鏁翠綋娓呫€?      璇佹嵁锛歚linux-build-gate.sh:60 rotate_logs()` / `:79 cleanup()` / `:83 trap cleanup EXIT`�?- [x] 鏄惧紡浼犲弬鍒嗘敮鏃?PID 鍞竴鍖栵紙鐢查檮鍔犺瀵燂紝鍙帴鍙楋級锛歚linux-build-gate.sh:32-34` 宸叉敞鏄?      "the caller is responsible for making an explicitly passed build-dir unique"�?
- [x] P1锛歀inux 闂ㄧ鏀瑰湪 WSL 鍘熺�?ext4 宸ヤ綔鍓湰鏋勫缓锛堥伩寮€ `/mnt/f` 9p 鎶栧姩锛夛紝�?LINUX GATE PASS 浣滀负缁胯瘉鍙俊銆?      `linux-build-gate.sh:35` 榛樿�?`BUILD_DIR="${TMPDIR:-/tmp}/rtsc-gate-build.$$}"` �?鍘熺�?FS + PID 鍞竴鍖栥€?- [x] 浣庯細`linux-gate-logs.`锛堢┖鍚庣紑锛変細琚綋 PID 鐩綍锛涘悓�?mtime �?`ls -1dt` 鎺掑簭涓嶇‘瀹氾紙涓嶅奖鍝嶆湁鐣屾€э級銆?      `linux-build-gate.sh:61-65` 娉ㄩ噴璁板綍璇ョ己闄蜂笌瀹炴祴锛�?75-80` �?basename 褰㈢姸鍖归厤 + `case "$suf" in ''|*[!0-9]*) continue` 璺宠繃绌?闈炴暟瀛楀悗缂€銆?
## W11 涓荤粯鍒?orders + ROP 寮曟搸锛堣繘琛屼腑锛屽弻瀹¤+鎵ц涓夎鑹诧級

渚濇嵁锛歔MS-RDPEGDI] 2.2.2.1锛坉rawing orders�? 2.2.2.2锛坥rder encoding�? 2.2.2.2.1.1.1.7锛圧OP3 琛級銆?鍒嗗眰锛歚rtsc_proto`锛堢函鍗忚瑙ｇ爜锛屽彧�?`rtsc_crypto`锛夆�?`rtsc_render`锛堣鍗曞簲鐢紝閾?proto+ui锛夆�?`rtsc_client`�?
- [x] 鍒ゆ�? B1锛歚ReadFourByteUnsigned` c=1/c=2 鍥涘垎鏀紙鍙屽鐩栫珷锛岀敳鍙樺紓 6 澶勭炕绾級
- [x] 鍒ゆ�?a ROP2锛歚rop.h/.cpp` 16 �?RPN 宸垎锛堢嫭�?`RpnEval`�? 鏈煡鐮佹亽绛夊绾︼紱6 tests/1188 checks锛涘彉寮?4/4
- [x] 鍒ゆ�?b ROP3锛歚kRop3Table[256]`锛埪?.2.2.2.1.1.1.7 鎺ㄥ锛? `rop3_index_from_code`/`rop3_eval`/`rop3_apply_per_channel`�?      14 tests/22982 checks锛涘彉寮?5/5
- [x] 鍒ゆ�?a锛歚OrderHeader` + `ParseOrderHeader`锛坒ieldFlags 鍔ㄦ€佸瓧娈碉級+ `ui::Surface::SetPixel/Line`锛圠iang-Barsky+Bresenham锛夛�?
      orders 23/147銆乻urface 15/928锛涘彉寮?7/7
- [x] 鍒ゆ�?b锛欴stBlt/OpaqueRect/ScrBlt锛圫crBlt 鍏堝揩鐓ф簮锛岄噸鍙犳棤鎷栧奖锛夛紱orders 34�?5 tests/633�?113 checks锛涘彉寮?4/4
      - [x] 鍒嗗眰鏁存敼锛歚Apply*` �?`rtsc_proto` 杩佽嚦鏂板缓 `rtsc_render`锛坧roto 鎭㈠闆?UI 渚濊禆锛夛紱鐢蹭箼鍙屽鐩栫�?
      - [x] ScrBlt 骞插噣鏂█ `scrblt_overlap_right_shift_preserves_source_pixels`�?6 鍍忕礌閫愬儚绱狅紝鍘诲揩鐓у彉寮傛柇瑷�?RED 闈炲穿婧冿級
- [x] 鍒ゆ�?b2锛歅atBlt锛堥�?`BS_SOLID`/`BS_NULL`锛夛紱`BrushExtra` 7B �?`BS_PATTERN` �?fieldFlags 鍙屽�?fail-closed�?      `BS_SOLID` P=ForeColor锛汬ATCHED/PATTERN鈫抈kUnsupported` 涓嶇敾閿欙紱44 tests/1342 checks锛涚�?4 鍙樺紓鍏?RED
- [x] 鍒ゆ�?b3a锛歅atBlt `BS_HATCHED`(6 �? �?`kHatch` 閫愬瓧鍙?FreeRDP `GDI_BS_HATCHED_PATTERNS`�?*0=鍓嶆�?1=鑳屾�?*銆丮SB=鏈€宸︼�?
      `hatch>0x05`鈫択Unsupported�?9 tests/4179 checks锛涘彉寮?3/3锛涚敳鐙珛 4 鍙樺�?RED
- [x] 鍒ゆ�?b3b锛歅atBlt `BS_PATTERN` �?`pat[i]=brush_extra[6-i]`(椤惰鈫掑€掓暟�?�?銆乣pat[7]=brush_hatch`(搴曡�?�?      `(pat[py]>>(7-px))&1`锛涘畼鏂瑰悜�?`{0x02..0x80}`+`0x01` �?**瀹屾�?8 涓诲瑙?*�?4 tests/4493 checks锛涘彉寮?4/4�?      鐢查€氳繃锛堝叾鎵嬬畻浣嶆槧灏勮璇?`>>(7-px)` �?`>>px` 宸叉洿姝ｏ級锛涗富浠ｇ悊 Python 閫愬瓧澶嶇畻纭�?`is_full_diag=True`
- [x] 鍒ゆ�?c锛歚OrderEngine` + `graphics` 鍒嗘淳锛�?/M2/M4/M5/M6锛夈€傚凡浜や粯 63 tests/4569 checks锛涚敳涔欎氦鍙夋牳瀵癸�?
      **D1锛堥珮锛岀湡缂洪櫡�?* PatBlt �?`kNoOp`(BS_NULL/闆惰礋灏哄) 琚鍏?`unsupported` �?`unsupported>0` �?`break`
      �?�?PDU 鍚庣画璁㈠崟鍏ㄤ涪锛堢敳涔欏悇鑷嫭绔嬬孩璇?`applied=0 unsupported=1`锛夛紱淇涓紙鎷?`noop`/`unsupported`/`unknown_order_type`�?      涓鏉′欢鏀?`truncated||failed>0||unknown_order_type`锛夛紱D2锛坅pplied=璁㈠崟鏉℃暟娉ㄩ噴锛夈€�?锛坉efault 娉ㄩ噴涓庤鏁颁竴鑷达級銆丏4锛堟嫾鍐欙級涓€骞朵慨銆?      瑙勮寖宸插彇�?      `TS_UPDATE_ORDERS_PDU_DATA` = shareDataHeader(18B) + updateType(2B)=0x0000 + pad2OctetsA(2B) + **numberOrders(2B)**
      + pad2OctetsB(2B) + orderData锛沗DRAWING_ORDER` = controlFlags(1B) + orderType(**�?TS_TYPE_CHANGE 鏃跺瓨鍦?*)
      + fieldFlags(鍙橀�? + bounds(�?TS_BOUNDS 涓旈�?TS_ZERO_BOUNDS_DELTAS) + primaryOrderData�?      controlFlags锛歚TS_STANDARD 0x01`(蹇呴�?/`TS_BOUNDS 0x04`/`TS_TYPE_CHANGE 0x08`/`TS_DELTA_COORDINATES 0x10`/
      `TS_ZERO_BOUNDS_DELTAS 0x20`/`TS_ZERO_FIELD_BYTE_BIT0 0x40`+`BIT1 0x80`(鏈熬鍏ㄩ浂 fieldFlags 瀛楄妭鐪佺暐璁℃�?�?      鍙﹀�?`OrderBodyState` 娉ㄩ噴琛ャ€屽瓧娈靛洖鍐欑粡 helper 寮曠敤鍙傛暟�?- [x] 鍒ゆ�?d-1/2锛歴econdary 澶达紙`orderLength+13`锛屽疄闄呴暱搴︼�? 鏈�?secondary 鎸夐暱搴﹁烦�?+ `CACHE_BRUSH_ORDER` 鍏ョ紦�?+
      `TS_CACHED_BRUSH` 瑙ｆ瀽锛坄BrushCacheView`锛屼�?BMF_1BPP锛涙湭鍛戒腑鈫択Unsupported 涓嶄腑姝級�?4 tests/4697 checks锛涘彉寮?4/4�?      ALTSEC锛堜�?TS_SECONDARY�? 瀛楄妭澶达級**fail-closed**锛坄ParseSecondaryOrderHeader` 鎷掓枼锛涙浘鏄湡缂洪櫡锛屽凡淇級
- [x] 鍒ゆ�?d-3锛歚COMPRESSED_COLOR_BRUSH`�? 鑹插帇缂╋級鈥斺€擿ClassifyBrushForm`锛坄BMF_1BPP`鈫抦ono锛沗bytes==16+4*bpp`�? 鑹插帇缂╋紱
      `bytes==64*bpp`鈫掓湭鍘嬬缉锛涘叾瀹冣啋`InvalidField`锛夛紱`P1..P64` 2bit/鍍忕礌锛�?=鏈€�?2 浣嶏�? 琛屽弽杞紱棰滆壊琛?0..3鈫抍olor1..4�?      鎵撳�?8BPP鈫択Unsupported(鏃犺皟鑹叉澘)/16BPP R5G6B5/24BPP RGB/32BPP RGB�?03 tests/5793 checks锛涘彉寮?3/3 RED锛涘弻瀹＄洊绔?�?- [x] 鍒ゆ�?e锛歚orderSupport` 瀵归�?鈥斺�?绱㈠紩鏄?*鍗忓晢绱㈠紩**锛堥�?orderType锛夛細`{0x00 DstBlt, 0x01 PatBlt+OpaqueRect, 0x02 ScrBlt}`�?      �?`{0x00,0x01,0x02,0x03,0x04,0x0A,0x0B,0x1C}` �?MemBlt/Mem3Blt/SaveBitmap **铏氬亣澹版槑**宸插垹锛?      `SOLIDPATTERNBRUSHONLY` **瑁佸畾涓嶇疆�?*锛坔atched 宸插疄鐜般€佺紦瀛樼敾绗斾粎 1BPP銆乽nsupported 涓嶄腑姝級�?      capabilities 39 tests/274 checks锛涘彉寮?M1/M2/M3 + E1/E2/E3 �?RED锛涘弻瀹＄洊绔?- [x] 鍒ゆ�?f�?*slow-path orders 鍒嗘�?* 鈥斺�?鏂板�?`ParseOrdersUpdateBody`锛坄kBodyHeaderSize=6`銆佷�?`pad2OctetsA` 璧凤�?
      fast/slow **鍏辩�?*鍚屼�?body 瑙ｆ瀽涓?4096 涓婇檺锛夛紱`graphics.cpp:100-114` slow 鍒嗘敮浼?`update_data.data()`�?*�?+2**锛夆�?
      `order_engine_.Apply`锛沗graphics.h:59` **鍗曚�?`order_engine_`** �?fast/slow 鍏辩敤锛堣法 PDU 鐘舵€佷竴鑷达級�?      `capabilities.h` 甯搁噺琛ャ€屼粎娴嬭瘯闃插洖褰掋€嶆敞閲娿€俹rders **87 tests/4712 checks**銆乬raphics **7 tests/44 checks**�?      鍙樺�?M1/M3 缁忕敳鍦ㄧ湡瀹炲浠跺�?RED锛涘弻瀹＄洊绔?�?- 楠屾敹锛氭瘡鍒ゆ�?= 涓ゅ璁＄嫭�?+ 鎵ц TDD + 鍙樺紓鍙嶈瘉 + C0 鍙屽钩鍙?+ 鎸囩汗锛涘弻瀹′竴鑷寸洊绔犳柟涓洪€氳�?


## 鐪熸満鑱旇皟锛?026-10-25锛屽嚟鎹敱鐢ㄦ埛鎻愪緵�?
- **鍑�?*锛氳处鍙?`MicrosoftAccount\windowsvipcuv@live.cn`锛屽瘑鐮?`yy520o!!`�?*涓や�?`!`**锛涙渶鍒濆皯涓€�?`!` 瀵艰�?`0xC000006D`锛夈�?  鐩�?`192.168.1.7:3389`锛圵indows 11 22H2锛屾満鍣ㄥ�?`DESKTOP-5BFDKO3`锛夈�?- **鍒拌揪闃舵**锛歑.224 �?MCS �?TLS �?CredSSP锛圢TLMv2+MIC+CBT锛夆�?**Client Info PDU sent**锛坄rtsc_connect` exit 0锛夛�?
  `rtsc_gui` �?`session active` + 鏁板抚娓叉煋�?- **CredSSP 淇锛堝弻瀹＄洊绔狅級**锛歚security_layer.cpp:268-283` `complete()` 鍒嗘�?*琛ュ�?`BuildStep5` �?step 5(authInfo)**
  锛堝師鐩存帴�?EUAR �?姝婚�?�?鏈嶅姟鍣ㄥ叧闂級銆?- **BitmapCacheRev2 淇锛堝弻瀹＄洊绔狅級**锛歚BitmapCacheRev2CapabilitySet` 鍥哄�?**40 瀛楄�?*锛堝�?19 瀛楄妭锛屾紡 `Pad2`/`Pad3`锛夈�?- **鐪熸満鐜拌�?*锛歛ctive 鍚庢湇鍔″櫒�?`SetErrorInfo(ERRINFO_NONE=0)` �?`SaveSessionInfo` �?VC PDU �?**鍏抽�?*�?*浠庝笉鍙戜綅�?*锛堣〃闈㈠叏榛戯級銆?  - **2026-11-05 澶嶆祴鎺ㄧ炕**锛氬悓涓€鐩爣銆佸悓涓€鍑嵁锛宍rtsc_gui --tls-insecure --seconds 12` 娓叉煋鎴愬姛
    1299466/1310720 闈為粦鍍忕礌�?9.14%锛夈�?26 鑹层€乥it-exact 1:1銆傚綋鏃?鍏ㄩ�?鐨勬牴鍥犳鏄湰鏉＄洰
    绱ф帴鐫€璁板綍鐨勯潤�?VC 鏈�?`channel_id` 鍒嗘淳锛堝凡淇級锛岄潪鏈嶅姟鍣ㄤ晶闂銆?    璇佹�?`evidence/real-server-20261105/gui-run.txt` + `SUMMARY.md`�?  - 瀹¤缁撹锛?*post-active 鏂繛鍦ㄦ湇鍔″櫒�?*锛堝鎴风宸叉纭埌�?active锛涚�?**Windows 11 Home 涓嶆敮鎸?RDP 瀹夸�?*锛夈�?  - 瀹㈡埛绔湡瀹炵己鍙ｏ紙宸蹭慨锛夛細**闈欐�?VC锛坮dpdr/cliprdr/rdpsnd锛夋湭鎸?`channel_id` 鍒嗘�?*锛堝師琚浘褰㈠眰鍚炴帀锛夛�?
    宸插�?`SetChannelHandler` + �?`McsSendData::channel_id` 鍒嗘淳锛屼笖 handler **鏀?`sd.user_data`**锛坄channelPduHeader` 鍦ㄥ叾鍐咃級�?- **鐢ㄦ埛鍙墽琛岄獙璇?*锛氣�?鏈嶅姟鍣?�?璁剧疆鈫掔郴缁熲啋鍏充簬 �?**Edition**锛圚ome 涓嶆敮鎸?RDP 瀹夸富锛夛紱
  �?鏈嶅姟鍣ㄤ簨浠舵煡鐪嬪櫒 `TerminalServices-LocalSessionManager`锛涒�?绯荤粺鑷甫 mstsc 杩炲悓涓€鏈嶅姟鍣ㄥ鐓э紱鈶?�?Win11 Pro/Enterprise 澶嶆祴銆?- **璇佹�?*锛歚docs/real-server-investigation.md`锛堣皟鏌ユ姤鍛婏級銆乣scripts/real-server-test.ps1`锛堝氨缁剼鏈紝鍑嵁浠庣幆澧冨彉閲忚鍏ワ級�?- **褰撳�?C0**锛歐indows `ctest` 37/37锛汱inux 闂ㄧ�?PASS 36/36锛沗rtsc_orders_tests` 103/5793锛沗rtsc_security_tests` 16/118�?  `rtsc_capabilities_tests` 41/310�?

## 鏀跺熬�?026-10-25�?
- **鐩爣鍏抽棴锛坈omplete�?*锛氱湡鏈?`192.168.1.7` 绔埌绔埌 **active session 骞舵覆鏌撴�?*锛坄1301681 non-black / 22 colours / 30 frames`锛夈�?- **鏍瑰洜閾撅紙5 澶勫鎴风缂洪�?+ D�?*锛欱1 `extra_flags=0x0001`锛汢2 fast-path 鍓ョ锛�? `kHeaderSize=18`锛汢4 RLE 绾挎€э紱B5 杈撳叆缁?`SendPdu`锛汥 `SPECIAL_FGBG` 闅愬�?mask 鈥斺�?**鍙屽鐩栫珷**�?- **C0**锛歐indows 37/37锛汱inux 闂ㄧ�?PASS 36/36�?- **闈為樆鏂洸�?*锛欶GBG run>8 mask 鍒嗘�?/ MEGA_MEGA 鍙樹�?/ headless 鏈夌晫閫€鍑洪獙鏀朵竴鑷存€с€?- **鍚庣画鍙€?*锛氣�?淇洸鍖猴紱�?瀹屾�?VC 鍗忚锛涒憿 �?Android/鍏跺畠骞冲彴�?

## 椤圭洰鎰挎櫙�?026-10-25 鐢ㄦ埛鏄庣‘锛?
- **銆屾垜浠笉瑕佹€ワ紝浣嗘垜浠鍋氬ソ锛屼繚璐ㄤ繚閲忥紝璇寸櫧浜嗚繖涓氨鏄紑婧愮増鏈殑杩滅▼妗岄潰銆傘€?*
- �?鐩�?= **寮€婧愮増杩滅▼妗岄�?*�?*瀹㈡埛绔ā寮?+ 鏈嶅姟鍣ㄦā寮?*锛堟湇鍔″櫒妯″紡鏄牳蹇冿紝�?**Windows 瀹跺涵鐗堜笉鑳戒綔涓?RDP 瀹夸�?*锛屽繀椤昏嚜宸遍€嗗悜瀹炵幇锛夈€?- **鑺傚�?*�?*涓嶈刀杩涘�?*锛堢敤鎴烽�?*涓€涓湀**锛夛�?*淇濊川淇濋噺**锛氱淮鎸佽川閲忛棬锛堜袱瀹¤鐙�?+ 鍙樺紓鍙嶈瘉 + C0 鍙屽钩鍙?+ 鎸囩汗锛夛紝�?*褰诲�?*鐨勯€嗗�?鐮旂�?瀹炵幇涓庡璁°€?- **宸茶揪鎴?*锛氬鎴风 �?鐪熷�?Win11 Pro 鏈嶅姟鍣?�?**active session 骞舵覆鏌撴�?*锛堟渶闅剧殑绗竴姝ワ級锛涚缉鏀?鑷姩浼哥缉宸插疄鐜般€?- **鍦ㄩ�?*锛歊DP 鏈嶅姟鍣ㄥ熀纭€灞傦紱rdpsnd 闊抽锛涚獥鍙ｆ湭鍝嶅簲/杈撳叆淇�?- **鍚庣�?*锛氬畬鏁?VC 鍗忚锛坈liprdr/rdpdr/rdpsnd/drdynvc锛夈€佸鏄剧ず鍣ㄣ€丷AIL銆丷D Gateway銆佹€ц兘鍩哄噯銆?

## mstsc 鍔熻�?浣撻獙瀵归綈娓呭崟锛堥€愰」鎺ㄨ繘渚濇嵁锛?026-10-25�?
**鐢ㄦ埛鍘熻瘽**锛氥€屾垜浠€愪釜鎺ㄨ繘鎶婃墍鏈夌殑缁嗚妭鎵€鏈夌偣鍏ㄩ儴鍋氬ソ锛屽く瀹炴妸鏄撶敤鎬ф媺鏇笺€傛垜鍠滄寰蒋鐨勮繙绋嬫闈紝浣嗘垜涓嶅枩娆㈠井杞殑鎬佸害銆傘€?�?鐩爣锛?*浣撻獙瀵归�?mstsc锛屼絾寮€婧愬疄�?*�?*閫愮偣鍋氶€忋€佹槗鐢ㄦ€уく�?*�?
### A. 杩炴帴涓庡畨�?- [ ] 涓绘満/绔�?�?鐢ㄦ埛锛?*淇濆瓨鍑嵁**锛堢瓑浠?cmdkey / RDP 鏂囦欢锛夛紱**RDP 鏂囦欢瀵煎�?瀵煎�?*
  - [x] .rdp 缂栬В鐮侊紙鎵?63锛歅arse/Write + 9 tests/54 checks + M77锛涜�?docs/spec/rdp-file-evidence.md�?  - [x] GUI 瀵煎叆鎺ョ嚎锛堟�?64�?-rdp-file + ResolveEndpoint 浼樺厛绾?+ M78锛涙墜宸ラ獙璇侀潪娉曞湴鍧€閫€�?2�?  - [x] 瀵煎嚭锛堟壒165�?-save-rdp + FormatFullAddress + M79锛涘鍏モ啋瀵煎嚭寰€杩旀墜宸ラ獙璇侊�?
  - [x] 閲嶅畾鍚戝睘鎬ф槧灏勶紙鎵?66锛歳edirectclipboard/audiomode �?闈欐€侀€氶亾鍒楄〃锛�?0�?  - [x] drivestoredirect �?rdpdr 璁惧锛堟壒167锛欴riveRedirectToSpec + M81锛涙湰鏈?rtsc_server 绔埌绔獙璇侊�?
  - [x] GUI 鑿滃崟鈥滀繚瀛樿繛鎺ユ枃浠垛€濓紙鎵?68锛欱uildSessionRdpFile + 鑿滃崟鍛戒护 + M82锛涜彍鍗曠偣鍑绘湭浜や簰楠岃瘉锛?  - [x] 淇濆瓨鍑嵁锛堟�?69锛欳redentialStore + TERMSRV/<host> + --save-credential/--use-credential + M83锛涙湰鏈?cmdkey 绔埌绔獙璇侊�?
- [ ] NLA锛圕redSSP/NTLM锛夈€乀LS锛圫Channel/OpenSSL锛夈€丼tandard RDP Security銆佽鍙紙鑷缓锛?
- [x] **RD Gateway圱S Gateway�?*銆佹湇鍔″櫒韬唤楠岃瘉绾у埆銆佽瘉涔︽牎楠岋紙褰撳墠 kInsecure锛屽簲鍙厤�?- [~] 鏅鸿兘鍗?/ Kerberos锛堝煙锛?      - [x] **鏅鸿兘鍗″崗璁�?+ 閫氶亾鎺ョ嚎锛堟�?1 `e59b8fd`�?*锛歂DR 绫诲瀷搴忓垪�?v1�?            SCARD_IOCTL 鏋氫妇锛堟寜 [MS-RDPESC] 3.1.4锛夈�?0 �?call 瑙ｆ�?+ return 缂栫爜銆?            `ISmartCardBackend` 骞冲彴鏃犲叧鎺ュ彛銆乄in32 鍔ㄦ€佸姞杞?winscard.dll�?            绌哄悗绔€乺dpdr 璁惧澹版槑锛圖TYP=0x20/SCARD�? IRP_MJ_DEVICE_CONTROL 鍒嗘�?[BASH:.\build\Release\rtsc_gateway_tests.exe]；process.md:162 勘察结论"实现完整且合�?。仅 `--gateway-insecure` 降级；CertSSP step5 明文密码（`credssp.cpp:391`）仅做诊断探测，不接入生产�?[BASH:.\build\Release\rtsc_gateway_tests.exe]；process.md:162 勘察结论"实现完整且合�?。仅 `--gateway-insecure` 降级；CertSSP step5 明文密码（`credssp.cpp:391`）仅做诊断探测，不接入生产�?
      - 娴嬭瘯锛歚test_smartcard` 59/151銆乣test_smartcard_channel` 18/111锛涘彉寮?6 缁勫叏绾?      - GUI锛歚RTSC_REDIRECT_SMARTCARD` 寮€鍏筹紱`kCmdToggleSmartCard` 鏀逛负鎶ュ憡鐘舵€?      - [x] **鍏ㄩ�?W 鍙樹綋宸插疄�?*锛堟�?48-156锛夛細LISTREADERSW銆丆ONNECTW�?            STATUSW銆丟ETSTATUSCHANGEW銆丩OCATECARDSW銆丷EADCACHEW�?            WRITECACHEW銆丩ISTREADERGROUPSW銆丩OCATECARDSBYATRW�?            鏈嶅姟绔啋瀹㈡埛绔?[MS-RDPESC] IOCTL 宸插叏閮ㄥ疄�?      - [ ] **鏈仛鐪熷疄 Windows 鏈嶅姟绔簰鎿嶄�?*锛堟湰鏈烘棤鍗＄�?鏈嶅姟锛夈€倃inscard 鍔ㄦ€佸姞杞?            瀹炴�?EstablishContext=0x8010001D(SCARD_E_NO_SERVICE)锛氱粦瀹氭垚鍔熴€佹湇鍔＄己澶?            鏃舵纭檷绾э紝闈炵┖�?      - [x] ISVALIDCONTEXT锛堟�?34锛歚IsValidContext` 鍚庣�?+ proto Long_Return +
            rdpdr 鍒嗘淳锛�?8 绾㈢豢璇侊級
      - [x] GETATTRIB锛堟�?35锛歚GetAttrib` 鍚庣�?+ proto GetAttrib_Call/Return +
            rdpdr 鍒嗘淳锛岄暱搴︽帰娴?瓒呭閲忚涔夛紱M49 绾㈢豢璇侊級
      - [x] SETATTRIB锛堟�?36锛歚SetAttrib` 鍚庣�?+ proto SetAttrib_Call锛圢DR 闀垮害
            涓€鑷存€ф牎楠岋�? rdpdr 鍒嗘淳锛�?0 绾㈢豢璇侊級
      - [x] LOCATECARDSA锛堟�?37锛歚LocateCards` 鍚庣�?+ proto LocateCardsA_Call
            锛堝鐢?ReaderStateA 鏁扮粍瑙ｆ瀽锛? LocateCards_Return 缂栫�?+ rdpdr
            鍒嗘淳锛�?1 绾㈢豢璇侊級
      - [x] READCACHEA锛堟�?38锛歚ReadCache` 鍚庣�?+ proto ReadCacheA_Call
            锛圲UID 16 瀛楄妭锛? ReadCache_Return 缂栫�?+ rdpdr 鍒嗘淳锛�?2 绾㈢豢璇侊級
      - [x] WRITECACHEA锛堟�?39锛歚WriteCache` 鍚庣�?+ proto WriteCacheA_Call
            锛圲UID 16 瀛楄妭銆乸bData 闀垮害涓€鑷存€э級+ Long_Return + rdpdr 鍒嗘淳锛?            M53 绾㈢豢璇侊級
      - [x] GETREADERICON锛堟�?40锛歚GetReaderIcon` 鍚庣�?+ proto
            GetReaderIcon_Call锛圵CHAR [string]�? GetReaderIcon_Return 缂栫�?
            锛堜笂闄?4 MiB�? rdpdr 鍒嗘淳锛�?4 绾㈢豢璇侊級
      - [x] GETDEVICETYPEID锛堟�?41锛歚GetDeviceTypeId` 鍚庣�?+ proto
            GetDeviceTypeId_Call锛堝鐢?Context+WCHAR�? Return 缂栫�?
            锛堝け璐ヤ篃�?dwDeviceId�? rdpdr 鍒嗘淳锛�?5 绾㈢豢璇侊級
      - [x] GETTRANSMITCOUNT锛堟�?42锛歚GetTransmitCount` 鍚庣�?+ proto
            GetTransmitCount_Call锛圧EDIR_SCARDHANDLE�? Return 缂栫�?
            锛堝け璐ヤ篃�?cTransmitCount�? rdpdr 鍒嗘淳锛�?6 绾㈢豢璇侊紱鍚屾壒鏇存
            3.1.4 绔犺妭鍙峰紩鐢�?
      - [x] LOCATECARDSBYATRA锛堟�?43锛歚LocateCardsByAtr` 鍚庣�?+ proto
            LocateCardsByAtrA_Call锛圓TR mask 鏁扮�?+ ReaderStateA�? Return
            缂栫爜澶嶇敤 + rdpdr 鍒嗘淳锛�?7 绾㈢豢璇侊級
      - [x] ACCESSSTARTEDEVENT锛堟�?44锛歚AccessStartedEvent` 鍚庣�?+ proto
            4 瀛楄妭瑁歌浇鑽风壒鍒?+ Long_Return + rdpdr 鍒嗘淳锛�?8 绾㈢豢璇侊級
      - [x] CANCEL锛堟�?45锛歚Cancel` 鍚庣�?+ proto 澶嶇�?Context_Call +
            Long_Return + rdpdr 鍒嗘淳锛�?9 绾㈢豢璇侊級
      - [x] STATE锛堟�?46锛歚State` 鍚庣�?+ proto State_Call/State_Return
            锛堜笁鎬侊細鎺㈡�?绌哄閲?瓒呭閲忥紝cbAtrLen�?6�? rdpdr 鍒嗘淳锛?            M60 绾㈢豢璇侊級
      - [x] RECONNECT锛堟�?47锛歚Reconnect` 鍚庣�?+ proto Reconnect_Call/
            Reconnect_Return锛堝け璐ヤ篃�?dwActiveProtocol�? rdpdr 鍒嗘淳锛?            M61 绾㈢豢璇侊級
      - [x] LISTREADERSW锛堟�?48锛歚ListReadersW` 鍚庣�?+ proto 澶嶇�?
            ListReaders_Call + 瀹藉瓧绗﹀瀛楃涓茶繑鍥炴牎楠岋紱M62 绾㈢豢璇侊級
      - [x] CONNECTW锛堟�?49锛歚ConnectW` 鍚庣�?+ proto ConnectW_Call 瀹藉瓧绗?            reader + 杩斿洖澶嶇敤 Connect_Return锛汳63 绾㈢豢璇侊級
      - [x] STATUSW锛堟�?50锛歚StatusW` 鍚庣�?+ proto 澶嶇�?Status_Call +
            瀹藉瓧绗﹁繑鍥炴牎楠岋紱M64 绾㈢豢璇侊級
      - [x] GETSTATUSCHANGEW锛堟�?51锛歚GetStatusChangeW` 鍚庣�?+
            ScardReaderStateW/ReadReaderStateArrayW + 杩斿洖澶嶇敤 A�?            M65 绾㈢豢璇侊級
      - [x] LOCATECARDSW锛堟�?52锛歚LocateCardsW` 鍚庣�?+ proto
            ParseLocateCardsW锛堝瀛楃�?cards/reader�? 杩斿洖澶嶇敤 A�?            M66 绾㈢豢璇侊級
      - [x] READCACHEW锛堟�?53锛歚ReadCacheW` 鍚庣�?+ proto ParseReadCacheW
            锛堝瀛楃�?lookup name�? 杩斿洖澶嶇敤 A锛汳67 绾㈢豢璇侊級
      - [x] WRITECACHEW锛堟�?54锛歚WriteCacheW` 鍚庣�?+ proto ParseWriteCacheW
            锛堝瀛楃�?lookup name�? Long_Return 澶嶇�?A锛汳68 绾㈢豢璇侊級
      - [x] LISTREADERGROUPSW锛堟�?55锛歚ListReaderGroupsW` 鍚庣�?+ proto 澶嶇�?
            ListReaderGroups_Call + 瀹藉瓧绗﹁繑鍥炲鐢紱M69 绾㈢豢璇侊級
      - [x] LOCATECARDSBYATRW锛堟�?56锛歚LocateCardsByAtrW` 鍚庣�?+ proto
            ParseLocateCardsByAtrW锛圓TR mask 澶嶇�?A + �?reader 鏁扮粍锛夛紱
            M70 绾㈢豢璇侊級
      - 鏈嶅姟绔啋瀹㈡埛绔?[MS-RDPESC] IOCTL 宸插叏閮ㄥ疄鐜帮紙鍚叏�?W 鍙樹綋锛夛紱
        瀹㈡埛绔啋鏈嶅姟绔?Introduce/Forget/Add/Remove 涓嶅湪鏈澶勭悊鑼冨洿�?      - [x] 寰呭璁′笁闂紙鎵?57锛夛細Q1 杈撳嚭缂撳啿 0 涓嶈眮鍏嶏紙�?FreeRDP 涓€鑷达級锛?            Q2 瓒呮椂淇濈暀 reader_states锛堜慨澶嶇紪鐮佸櫒锛�?1锛夛紱Q3 瀹為檯闃诲涓哄畬鏁?            瓒呮椂锛堝彲�?INFINITE锛夛紝宸茶鍚庣画椤?      - [ ] 鏅鸿兘鍗?IOCTL 寮傛鍖栵紙宸ヤ綔绾跨▼ + �?CompletionId 鍥炲寘锛夛紝
            娑堥�?GetStatusChange 闀胯秴鏃跺�?UI 绾跨▼鐨勯樆濉烇紙Q3 鍚庣画锛?            - [x] 鍓嶇疆閲嶆瀯锛堟壒158锛夛細`BuildSmartCardCompletion` 涓庡彂閫佽В鑰︼紝
                  鍙湪宸ヤ綔绾跨▼杩愯锛汷utputBufferLength 杈圭晫娴嬭瘯 + M72
            - [x] 宸ヤ綔绾跨▼ + 瀹屾垚闃熷垪 + `PollSmartCard`锛堟�?59锛孧73�?                  鍚屾妯″紡榛樿涓嶅彉�?            - [x] rtsc_gui 鎺ョ嚎锛堟壒160锛夛細寮€鍚紓�?+ 姣忓抚杞 + backend
                  鍏堜�?rdpdr 澹版槑锛汻eset 閫掑�?generation 涓㈠純鏃т細璇濆湪閫斿搷搴?                  锛圡74�?      - [ ] Kerberos锛堝煙锛夋湭寮€�?      - 鍘嗗彶锛氭壒91 涔嬪墠璇ラ」涓?瀹屽叏鏈疄�?锛坄kCmdToggleSmartCard` 鍙湁甯搁噺瀹氫箟涓?            绐楀彛鎶曢€掞紝GUI 鏃犳秷璐硅€咃紝鍗忚渚ф�?MS-RDPESC 浠ｇ爜锛?- [x] **甯姪鑿滃崟**锛堟�?9 `c5f4139`锛夛細鏂板 `help_dialog_win32.{h,cpp}` 鍏充簬瀵硅瘽妗嗐€?      鏄庣‘涓嶅啋�?mstsc 鐨勫府鍔╂煡鐪嬪櫒锛堟湰椤圭洰鏃犲府鍔╁唴瀹癸紝閫嗗悜绾緥绂佹缂栭€犳棤璇佹嵁琛屼负锛?
### B-1. 缁樺埗璐ㄩ噺�?026-11-05 鐢ㄦ埛涓夎疆杩介棶鍚庡畬鎴愶�?

鐢ㄦ埛鍘熻瘽�?鏁翠釜鐢婚潰鏄棯鐑佺殑锛岄潪甯告姈�?�?鎴戞搷浣滆繙绋嬫嫋鍔ㄩ噷闈㈢殑绐楀彛鐨勬椂�?灏遍潪甯哥殑闂�?�?閲嶇粯娌℃湁杩欎箞瀹屾暣閲嶇粯�?�?瑕佸弻缂撳啿"�?涓€绉掗挓鏈€澶氬叚鍗佸抚锛?浣嗗ぇ澶氭暟鏃跺€欐槸涓嶆覆鏌撶�?�?
- [x] **鑴忕煩褰㈠眬閮ㄩ噸缁?*锛堟�?6 `5a04064`锛夛細`Rect` + `dirty_region()` +
      `MarkSurfaceRectDirty`锛涗綅鍥炬寜鐩殑鐭╁舰绮剧‘绱Н锛宱rders/璋冭壊鏉?鎸囬�?
      鏍峰紡鍥為€€鏁村睆锛坄coarse_dirty`锛夈�? 涓敤渚嬶紝鍙樺�?3 绾�?- [x] **灞€閮ㄥ悎鎴?*锛歚ScaleSurfaceClipped` + `RenderTo(dst, dirty)`
- [x] **灞€閮ㄤ笂浼?*锛歚Window::PresentRect`锛堥粯璁よ浆�?Present锛孹11/Wayland 涓嶅彉锛夛紱
      Win32 鍙浆鎹㈣剰鍖鸿鐩栫殑�?- [x] **WM_PAINT 灏婇�?rcPaint**锛堟�?7 `9418dc0`锛夛細鍘熷厛鏃犺鏇存柊鍖烘暣骞?BitBlt
- [x] **鍙岀紦鍐?*锛欴IB锛坄CreateDIBSection` + `mem_dc_`锛夊嵆鍚庣紦鍐诧�?
      �?`hbrBackground` 鏈缃紙绯荤粺涓嶆摝鑳屾櫙锛夛紝鍚堟垚鍏堝啓鍐呭瓨鍐嶄竴娆℃嫹灞?- [x] **60 fps 涓婇�?+ 绌洪棽涓嶆覆�?*锛歚kMinFrameInterval=16ms` 闂搁�?+ 鑴忓尯涓虹┖
      鏃舵暣甯ц烦杩囥€傛洿鏂板埌杈炬椂涓嶇珛鍗崇粯鍒讹紝鍙湪甯ц竟鐣屾彁浜?- [ ] 涓夌紦鍐诧細鏈疄鐜帮紱褰撳墠鍙岀紦鍐插凡婊¤冻闇€姹傦紝涓夌紦鍐插闈炲瀭鐩村悓姝ョ�?GDI 璺�?
      鏀剁泭鏈獙璇侊紙**鏈獙璇?*锛岄渶鍏堥噺鍖栨挄瑁傛槸鍚﹀疄闄呭彂鐢燂�?

### B-2. 鍙娴嬫€э�?026-11-05�?
鐢ㄦ埛涓ゆ瑕佹眰寤虹珛杩涚▼鍐?CDP 椋庢牸璋冭瘯閫氶亾锛堝弬�?`F:\VGWW` �?`--ui-debug-port`锛夛紝骞舵壒璇勭敤鎴浘+澶栭儴鎺㈤拡鐚滅敾闈€?
- [x] **UI 璋冭瘯閫氶亾楠ㄦ�?*锛堟�?0 `cf50660`锛夛細`rtsc_debug` 搴擄�?
      `POST /debug` 鎵瑰懡浠?+ `GET /health`锛屼�?loopback銆侀粯璁ゅ叧�?      鍛戒护鍦?UI 绾跨▼鎵ц锛? 鐢ㄤ�?22 妫€鏌ワ紝鍙樺紓 3 缁勶紙鍏朵腑 1 缁勬毚闇蹭簡
      鎴戠殑鍋囨祴璇曞苟宸查噸鍐欙�?
- [x] **`rtsc_gui` 渚ф帴�?`--ui-debug-port` �?`UiDebugHost` 瀹炵�?*锛堟�?2 `08750d9`锛夛�?
      鍙傛暟瑙ｆ�?+ 娓叉煋寰幆姣忚�?Pop 涓€鏉″懡浠ゅ苟缁勫揩鐓у簲绛旓紱鍛戒护�?ping/state/dirty�?      鏈�?缂哄�?op 涓€�?ok=false 骞跺洖鏄捐繚瑙勫€笺€侶TTP 绾跨▼涓?UI 绾跨▼缁?      `PendingCommandQueue`锛堜竴娆′竴鏉°€? 绉掕秴鏃讹級瑙ｈ€︼紝缁濅笉�?client/window�?      瀹炴祴锛堢湡�?192.168.1.7锛宍--ui-debug-port=17777`锛夛�?
      `state` = desktop 1280x1024 / view 1280x1024 / zoom 1 / fit true / frames_rendered 23 /
      loop_iterations 663 / input_events_sent 0 / session_active true / host 192.168.1.7 /
      backend win32锛沗dirty` = left0 top0 right0 bottom0 empty true锛沗ping` = pong true�?      `bad op` = ok false error "unknown op: zzz"锛沗/health` = 200 {"ok":true}�?- [x] 鍛戒护闆嗘墿灞曪�?*frames 閲囨牱搴忓垪锛堟�?4 `94b`�?026-11-05锛夊凡钀藉湴**鈥斺€擿DebugSnapshot::frame_samples` + `FormatFrameSamples` + `CommandRequestsFrames` + main.cpp 鐜舰缂撳啿锛坈ap 8锛夛紱鍙樺紓绾㈢豢璇?+ C0 鍏ㄩ�?0/0/69/69�?- [x] **input 娉ㄥ叆锛堟壒95�?026-11-06锛夊凡钀藉湴**锛歬ey/mouseclick/mousemove/wheel/unicode/text锛沗ToUiInputEvent(s)` 涓嬫矇鍒板簱锛沵ain.cpp �?`client.SendInput` 閫愭潯鍙戦€佸苟鍙粺璁℃垚鍔熸暟锛涗弗�?UTF-8鈫扷TF-16锛堟嫆缁濊秴 U+10FFFF/瓒呴�?鎴�?浠ｇ悊锛夛紱M1-M5 鍙樺紓绾㈢豢璇侊紱ctest 73/73�?- [x] **resize锛堟�?6�?026-11-06锛夊凡钀藉湴**锛歚CommandRequestsResize`/`ResizeRequest`/`FormatResizeReply`�?..65535 鏍￠獙锛沵ain.cpp �?`windows[0]->Resize`锛汳7 绾㈢豢璇侊紱ctest 73/73�?- [x] **JSON \uXXXX 瑙ｇ爜锛堟壒97�?026-11-06锛夊凡钀藉湴**锛歚FieldValue` 鏀寔 `\" \\ \/ \b \f \n \r \t` �?`\uXXXX`锛堝惈浠ｇ悊瀵癸級锛沗\u4E2D`/`\uD83D\uDE00`/`\n`/鍧忓崄鍏繘�?瀛ょ珛浠ｇ悊 鍏ㄨ鐩栵紱M8 绾㈢豢璇侊紱ctest gui_debug/ui_debug 鍏ㄧ豢銆?  浣欎笅寰呭姙锛氬姩鎬佸垎杈ㄧ巼锛圖ISP锛夈�?
### B. 鏄剧�?
- [x] 鍒嗚鲸鐜囥€佸叏灞忋�?*鏅鸿兘缂╂斁锛坰mart sizing�?*�?*澶氭樉绀哄櫒�?multimon銆乻pan�?*銆佺缉鏀撅紙杩炵画锛?      - 鍏ㄥ睆锛歚kCmdToggleFullscreen` -> `ToggleFullscreen(windows)`锛堟�?5 瀹炴�?RECT_CHANGED 鐢熸晥锛?      - 鏅鸿兘缂╂斁锛氭�?7 `9418dc0` GUI 榛樿�?fit=true锛堝疄娴?`scale 1.000 (fit)`�?        fit=0 鍙垏鍥?1:1锛涘簱灞傞粯璁や�?1:1锛岃�?test_view.cpp:972/1206�?      - 澶氭樉绀哄櫒锛歚--multimon` 姣忔樉绀哄櫒涓€�?+ span 鍗曠獥锛涙壒88 `8cd35a7` 璁╁绐?        涔熻蛋鑴忓尯锛坄RenderMonitorTo(index,dst,dirty,dst_dirty)`�? 涓敤渚嬶級
      - 杩炵画缂╂斁锛欳trl+婊氳�?/ 鑿滃�?13 妗ｏ紙`ApplyZoomInput`�?      - 鏈獙璇侊細鐪熸満鍙�?1 涓樉绀哄櫒锛坄monitor layout: 1 monitor(s)`锛夛�?
        澶氬睆璺緞鐩墠鍙湁鍗曞厓娴嬭瘯瑕嗙洊锛?*鏈仛鐪熸満鍙屽睆瀹炴�?*
- [x] 鑹叉繁锛?/15/16/24/32锛夛細鎵?8 `--bpp` + `ApplyClientColorDepth`锛堟�?[MS-RDPBCGR] 2.2.1.3.2锛汳9 绾㈢豢璇侊級
- [ ] 瀛椾綋骞虫粦銆佹闈㈠悎鎴愩€佽瑙夋牱�?- [ ] 甯х巼/鐢昏川锛堣繛鎺ヨ川閲忚嚜閫傚簲锛夈€佹寔涔呬綅鍥剧紦�?- [~] 鍔ㄦ€佸垎杈ㄧ巼锛圖ISP锛夛細wire 灞傘€乨rdynvc 閫氶亾銆丟UI `--disp`銆侀噸婵€娲汇€佹柇绾垮垎鏀€?  �?monitor 甯冨眬鍚堟硶鎬у潎宸插畬鎴愶紙�?9-108锛夛紱鐪熷疄鏈嶅姟鍣ㄩ獙璇佷笉鍙锛堟祴璇曟湇鍔″櫒�?  drdynvc/DisplayControl锛夛紝鐧昏涓烘湭楠岃瘉

### C. 鏈湴璧勬簮锛堣櫄鎷熼€氶亾�?- [x] **鍓创鏉匡紙cliprdr�?*锛氭枃鏈?鏂囦�?浣嶅浘锛堟壒161锛欳F_BITMAP鈫扖F_DIB
      鏄犲�?+ GDI 鍙ユ焺鏍煎紡涓嶅箍鎾?+ Win32 HBITMAP鈫扗IB 杞崲锛�?5 绾㈢豢璇併€?      杩滅�?wire 琛屼负浠?UNVERIFIED�?- [~] **椹卞姩鍣ㄩ噸瀹氬悜锛坮dpdr�?*锛氱鐩?鎵撳嵃鏈?涓插�?鏅鸿兘鍗?      - [x] 纾佺洏锛欳reate/Read/Write/Close/QueryDirectory/DeviceControl +
            QUERY_VOLUME_INFORMATION锛堟�?70锛歋ize/FullSize 绌洪棿淇℃伅 + M84�?      - [x] 鍗蜂俊鎭ˉ鍏紙�?71锛歏olume/Attribute/DeviceInformation 缂栫�?+ M85�?      - [x] SET_INFORMATION锛堟�?72锛欶ileDispositionInformation 鍒犻櫎銆?            FileRenameInformation 閲嶅懡鍚嶏紝鍧囧欢杩熷埌 Close 搴旂�?+ M86�?      - [x] 鐩綍鎺у�?minor 鍒嗗�?+ NotifyChange fail-closed锛堟�?73 + M87�?      - [x] QUERY_INFORMATION锛堟�?74锛欱asic/Standard/AttributeTag + M88�?      - [x] LOCK_CONTROL锛堟�?75锛氬唴瀛樺瓧鑺傝寖鍥撮�?+ M89�?      - [x] SET_VOLUME_INFORMATION锛堟�?76锛欶ileFsLabelInformation + M90�?            鍏ㄩ儴宸查€氬憡 drive IRP 鍧囨湁澶勭悊璺緞锛?      - [~] 涓插彛锛堟壒177锛歅ORT caps + SERIAL 閫氬�?+ create/read/write/close/
            control 璺�?+ M91锛涙�?78锛歐in32 COM 鍚庣�?+ 鏋氫�?+ M92锛涙�?79�?            `--redirect-com`/`RTSC_REDIRECT_COM`/`.rdp redirectcomports`
            鎺ョ�?+ M93锛涘緟鐪熸満楠岃瘉锛?      - [~] 鎵撳嵃鏈猴紙�?80锛歅RINTER caps + PRINT 閫氬�?EncodePrinterAnnounce +
            create/write/close/control 璺�?+ M94锛涙�?81锛歐in32 spooler 鍚庣�?
            锛圧AW�? 闃熷垪鏋氫妇 + `--redirect-printers`/`.rdp redirectprinters`
            鎺ョ�?+ M95锛涘緟鐪熸満楠岃瘉锛夛紱�?88锛歱rinter WRITE 瀹屾垚闀垮害=瀹為檯鍐欏叆瀛楄妭鏁帮紙M105锛夛紱鎵?89锛歊DP8 bulk 瑙ｅ帇绗竴闃舵锛�?06锛夛紱鎵?90锛歊DP8 bulk 瑙ｅ帇绗簩闃舵鈥斺€斾护鐗岃�?浣嶆�?鏈紪鐮佺洿�?鍖归�?閲嶅彔澶嶅埗�?4 娴嬭�?1139 妫€鏌ワ紝M107锛屽奖鍝嶉潰 11/11锛夛紱宸叉帴�?drdynvc锛堟瘡閫氶亾涓婁笅鏂?+ 澶辫触鍏抽棴锛孧108锛屽奖鍝嶉潰 9/9锛夛紱宸插惎�?VERSION3 鍗忓�?+ CAPS_RSP 搴旂瓟锛�?09�?4/508 鍏ㄧ豢锛夛紱Soft-Sync 缁忚鑼冩牳瀹炰粎鐢ㄤ簬澶氫紶杈撻毀閬擄紝鏈鎴风涓嶅惎鐢ㄩ毀閬撴晠涓嶅疄鐜帮紱寰呰�?4.2.1.1 鍏朵綑鏍锋湰
      - [x] FileId 澶嶇敤锛堟壒182锛歔MS-RDPEFS] 2.2.1.5.1锛宒rive/serial/printer + M96�?- [ ] **闊抽锛坮dpsnd�?*锛氳繙绋嬫挱鏀?鏈湴鎾斁/閲嶅畾鍚戯紱楹﹀厠椋庯紱鎽勫儚澶达紱**USB 閲嶅畾鍚?*
- [ ] 鍔ㄦ€佽櫄鎷熼€氶亾锛坉rdynvc�?- [~] drdynvc 澶氱洃鍚櫒锛堟壒100锛夛細DISP �?URBDRC 鍙叡瀛橈紙M12 绾㈢豢璇侊級锛汥ISP 閫氶亾灞傛壒101 瀹屾垚锛�?3 绾㈢豢璇侊級锛汫UI 鎺ュ叆鎵?02 瀹屾垚锛�?4 绾㈢豢璇侊級锛涢噸鏂版縺娲绘�?03 瀹屾垚锛�?5 绾㈢豢璇侊級锛涘崟鍏?椹卞姩绾ч獙璇佹壒104 瀹屾垚锛�?6 绾㈢豢璇侊級锛涚瓑寰呮€佸箓绛夋�?05 瀹屾垚锛�?7 绾㈢豢璇侊級锛涙柇绾垮垎鏀壒106 瀹屾垚锛�?8 绾㈢豢璇侊級锛涙�?83锛氭湇鍔＄鍙戣�?DYNVC_CREATE_REQ锛坙istener 鎺ュ�?鎷掔�?+ M97锛夛紱鎵?84锛欳loseChannel 鏈湴鍏抽棴 + 鍝嶅簲鍗曟閫氱煡锛�?8锛夛紱鎵?85锛氬帇缂?DATA 鍙橀�?Length + 璁℃暟涓㈠純锛圡99/M100锛夛紱鎵?87锛欴VC 鏁版嵁鍙戦€侀€氶亾鏍￠獙锛圡104�?- [~] DisplayControlClient锛堟�?01锛夛細caps 鍓嶇紦瀛樸€乧aps 鍚庤ˉ鍙戙€佽�?caps/闈炴�?monitor 鎷掔粷銆乧lose 澶嶄綅锛涙壒102 鎺ュ�?`--disp` �?resize鈫扴etMonitors锛涙�?03 澶勭�?Deactivate-All鈫扗emand Active锛涙�?04 琛ラ┍鍔ㄧ骇璺敱涓?kDeactivated 鍒嗘敮娴嬭瘯锛涙�?05 琛ラ噸澶?Deactivate-All 骞傜瓑娴嬭瘯锛涙�?06 琛ユ柇绾垮垎鏀祴璇曪紱鎵?86锛氫富灞忓師鐐逛笌闈㈢Н涓婇檺楗卞拰锛圡101/M102�?
### D. 杈撳叆涓庡揩鎹烽�?
- [ ] 閿洏锛堝惈甯冨眬锛夈€侀紶鏍囥€佺浉瀵归紶鏍囥€佹粴杞€佽Е�?- [~] **蹇嵎閿?*锛欳trl+Alt+End锛堢瓑浠?Ctrl+Alt+Del锛屽凡鏈夛級锛沇in 閿笁妯″紡锛堟�?12锛孧24锛夛紱Alt+Tab 鏈�?杩滅绛栫暐�?13 瀹屾垚锛�?5 绾㈢豢璇侊級锛涘叏灞忓垏鎹㈠凡鏈夛紱杩炴帴鏍忕姸鎬佹満�?27锛坄ui::ConnectionBar`锛孧40 绾㈢豢璇侊級锛沇in32 娓叉�?鎺ョ嚎鎵?28锛坮eveal/鐐瑰�?缁樺埗锛�?2 绾㈢豢璇侊級锛涚湡鏈鸿瑙夐獙璇佸緟�?- [x] 杈撳叆鍧愭爣**閫嗘槧灏?*锛堢缉鏀?骞崇Щ鍚庝粛鍛戒腑姝ｇ‘杩滅▼鍧愭爣锛夛細`MapViewportPoint` 涓績鐩镐綅鍙嶇�?+ `MapMonitorPointToDesktop`锛宼est_view �?`view_map_viewport_point_uses_render_phase_3_to_5` 瑕嗙洊锛�?1 鍙樺紓绾㈣瘉�?
### E. 浼氳�?
- [ ] **澶氫細璇?澶氱敤鎴?*锛堢嫭绔嬫垨鍏变韩妗岄潰�?- [ ] 浼氳瘽褰卞瓙锛坰hadow锛夈€佺鐞嗗憳妯″紡�?admin锛夈€乻pan 妯″紡
- [~] **鏂嚎閲嶈繛**銆佺綉缁滆嚜鍔ㄦ娴嬶細瀹㈡埛绔噸杩炶兘鍔涙壒122锛坄ConnectionDriver::ResetForReconnect` + `Client::Reconnect`锛屾惡甯?ARC cookie锛孧34 绾㈢豢璇侊級锛涙湇鍔″櫒 cookie 鏍￠獙涓庣画鎺ユ�?23锛坄ArcCookieStore` + `HandleClientInfo` resume锛孧35 绾㈢豢璇侊級锛汫UI 鑷姩閲嶈繛�?24锛坄ReconnectSchedule` + `main.cpp` reconnect loop锛孧36 绾㈢豢璇侊級锛涜櫄鎷熼€氶亾鐘舵€侀噸缃壒125锛坈liprdr/drdynvc/rdpdr/rdpsnd/display control �?`Reset()` + GUI 鎺ョ嚎锛�?7 绾㈢豢璇侊級锛況ail/rdpusb 閲嶇疆鎵?26锛坄RailClient::Reset`/`RdpUsbClient::Reset` + GUI 鎺ョ嚎锛�?8/M39 绾㈢豢璇侊級锛涚湡鏈烘柇绾块獙璇佸緟�?
### F. 鍛戒护琛屼笌鏄撶敤鎬?- [~] mstsc 绛変环鍙傛暟锛歚/v:host[:port]` `/w:N` `/h:N` `/f` `/span` `/multimon` `/admin`锛圕S_CLUSTER锛屾�?10锛孧22 绾㈢豢璇侊級宸插疄鐜帮紱`/public` `/edit` `/migrate` 鏄庣‘鎷掔粷锛堜笉鏀寔�?- [x] `--help` / `--version`锛堟�?11锛孧23 绾㈢豢璇侊級锛氱簿纭尮閰嶏紝閬垮厤 `/h:1080` 璇垽锛涜繘绋嬬�?exit 0
- [~] **杩炴帴鏍?*锛堝叏灞忔椂鎮诞锛夈€?*鎴�?*銆佺姸鎬佹樉绀猴紙鏍囬鏍?`host:port - RTSC - zoom N%` �?14锛孧26锛涜繛鎺ヤ俊鎭樉绀轰細�?ID/鐢ㄦ埛鎵?17锛孧29锛夈€侀敊璇彁绀哄彲璇伙紙Set Error Info 鏂囨�?+ 浼氳瘽缁撴潫鎵撳嵃锛屾壒116锛孧28�?  - 杩炴帴鏍忥細鐘舵€佹満�?27锛圡40锛夈€乄in32 娓叉�?鎺ョ嚎鎵?28锛圡42锛夊畬鎴愶紱鐪熸満瑙嗚楠岃瘉寰呭�?
  - 鎴浘锛氭壒129 瀹屾垚锛圴iew 鑿滃崟鈥滀繚瀛樻埅鍥?S)...鈥濃�?鏍囧噯淇濆瓨瀵硅瘽妗?�?`rtsc::gui::SaveScreenshotBmp` �?32bpp BMP锛涘懡鍚?`rtsc-screenshot-YYYYMMDD-HHMMSS.bmp` UTC锛汳43 绾㈢豢璇侊級
- [ ] 闊抽�?鐢昏�?甯﹀鑷€傚簲�?*鎬ц兘鍩哄�?*锛堝悶鍚?寤惰繜锛?
### G. 鏈嶅姟鍣ㄦā寮忥紙寮€婧愯В绂侊�?
- [ ] 鐙�?RDP 鏈嶅姟鍣紙瀹跺涵鐗堝彲鐢級锛涘鐢ㄦ埛骞跺彂锛涙闈㈡潵婧愶紙鎺у埗鍙版姄�?vs 铏氭嫙妗岄潰锛夛紱鑷缓璁よ�?璁稿�?


## 鏂规硶璁猴紙2026-10-25 鐢ㄦ埛鏄庣‘锛夛細**鍏ㄩ€嗗悜閲嶅仛**

- **鐢ㄦ埛鍘熻瘽**锛氥€屽井杞笉鏄兂瑕侀檺鍒?RDP 鍚楋紝寮€婧愮幇鍦ㄧ�?XRDP 涔熸槸閫嗗悜鍑烘潵鐨勶紝浣嗘槸鎴戜滑鍋忎笉锛屾垜浠缁欏畠鍏ㄩ€嗗悜閲嶆柊鍋氬嚭鏉ャ€傘€?- **瀹氫�?*锛氫笉鏄€岀敤鐜版垚寮€婧愩€嶏紙xrdp 涔熸槸閫嗗悜浜х墿锛夛紝鑰屾槸**浠庝簩杩涘埗鍏ㄩ€嗗悜銆侀噸鏂板疄�?* RDP 瀹㈡埛绔?+ 鏈嶅姟鍣ㄣ€?- **缁曞紑寰蒋闄愬�?*锛歐indows **瀹跺涵鐗堢鐢ㄤ�?RDP 鏈嶅姟鍣?* �?鎴戜滑蹇呴�?*鑷繁瀹炵幇鏈嶅姟�?*锛堝惈妗岄潰鏉ユ簮銆佽璇併€佽鍙級锛屼�?*浠绘�?Windows 鐗堟湰閮借兘浣滀�?RDP 瀹夸�?*�?
### 鏈嶅姟鍣ㄩ€嗗悜鐩爣锛圧EA 鍙栬瘉锛?- `termsrv.dll`锛圱erminal Services 鏈嶅姟锛夈€乣rdpdd.dll`锛圧DP 鏄剧ず椹卞姩锛夈€乣win32k.sys`/`win32kfull.sys`锛堟闈?绐楀彛锛夈€?  `termsrv` 鏈嶅姟銆乣TSConnection`/`RDPWD`锛堢洃鍚級銆乣rdpwsx`銆乣termdd`銆乣ntmssvc`�?- 瀹㈡埛绔€嗗悜鐩爣锛歚mstsc.exe` / `mstscax.dll`锛堝凡瀹屾垚澶ч儴鍒嗭級�?- **鏂规�?*锛歊EA锛圙hidra/鍙嶇紪璇?鍙栬瘉锛? 瑙勮寖锛圼MS-RDPBCGR]/[MS-RDPE*]�? 鐪熷疄鎶撳寘锛坧ktmon/Wireshark锛変笁閲嶄緷鎹�?
## 褰撳墠鎵规 N8�?026-10-28锛夛細瀹㈡埛绔€氶亾鎺ョ嚎琛ュ叏 + 鏈嶅姟鍣ㄦā寮忚矾�?
闃舵锛堢姸�?[ ]/[~]/[x]锛涙瘡闃舵鍐欐槑銆屽仛浜嗕粈涔堛€?銆屾€庝箞楠岃瘉銆嶏級锛?
### N8-0 宸叉彁浜ゆ敼鍔ㄧ殑琛ュ鐩栫�?[~]
- [~] S4 瀹㈡埛绔緭鍏ユ壂鎻忕爜杞彂淇锛堝師鎶?wParam VK 铏氭嫙閿爜�?set-1 鎵弿鐮佽浆鍙戯�?A'鈫扚7锛夆€斺€斿�?src/ui/window_win32.cpp 閿洏璺緞�?- [~] S5 RDP6 planar bottom-up 闀滃儚淇鈥斺€斿 src/proto/rdp6.cpp 琛屽簭锛圧LE/raw 涓€鑷存€с€乨elta 閾捐涔夈€侀噸閽?4 涓湡鏈涙槸鍚︽帺鐩栫己闄凤級銆?- 楠岃瘉鏂瑰紡锛氫袱瀹¤鐙珛鍑虹粨璁猴紙璺緞:琛岋級鈫?浜掑纾嬪晢 �?鍙屾柟涓€鑷存柟鍙洊绔狅紱瀹℃瘯鐢变富浠ｇ悊鐙珛澶嶈�?ctest 51/51 + build 闆惰鍛娿€?
### N8-1 瀹㈡埛绔櫄鎷熼€氶亾鎺ョ嚎缂哄�?[~]
- [~] S1 Gateway锛圱S Gateway锛夛細src/proto/gateway.cpp + src/net/gateway_transport.cpp **鍏ㄥ簱闆惰皟鐢ㄧ�?*锛堟浠ｇ爜锛夆�?鎺ョ�?GUI/Client�?- [~] S2 rdpusb锛歴rc/channel/rdpusb_client.cpp + src/usb/usb_win32.cpp **鍏ㄥ簱闆惰皟鐢ㄧ�?* �?鎺ョ嚎銆?- [~] S3 rdpdr锛歵ools/rtsc_gui/main.cpp:377 浠呰鏁板洖璋冿紝鐪熷疄 RdpdrClient 鏈帴绾?�?鎺ョ嚎锛堣澶囧垪琛ㄢ啋DeviceAnnounce鈫扗eviceReply鈫抙andle 璇诲啓锛夈€?- 楠岃瘉鏂瑰紡锛氭瘡椤瑰厛绾紙琛ユ帴绾垮墠鐨勫け璐ユ柇瑷�?鐪熸満缁熻涓?0锛夊悗缁匡紱鐪熸満缁熻蹇呴』鍑虹幇瀵瑰簲璁℃暟锛坈liprdr data_req/data_resp>0銆乺dpdr 璁惧鍒楄〃鍑虹幇銆乬ateway 鎻℃墜闃舵鎺ㄨ繘锛夛紱鍗曟�?+ ctest 鍏ㄧ�?+ Linux 闂ㄧ�?PASS�?
### N8-2 瀹炵綉浜や簰楠岃瘉琛ユ祴 [~]
- [~] P1 鍓创鏉垮疄闄呮暟鎹線杩旓紙杩滅 notepad 澶嶅�?�?鏈�?Get-Clipboard锛涘弽鍚?Set-Clipboard �?杩滅绮樿创锛夛紱褰撳墠浼氳�?A 缁熻�?remote_lists=0/data_resp=0 �?浠呰兘鍔涗氦鎹�?- [~] P2 鎵弿鐮佸疄缃戦獙璇侊紙杩滅鏁?'a' 蹇呴』鍑哄瓧�?a锛屼笉寰?F7锛夈�?- [~] P3 rdpdr 鎺ョ嚎鍒ゅ畾锛汸4 闊抽鎾斁鏂瑰悜锛堣繙绔挱鏀?vs 鏈湴鍥炴斁锛夛紱P5 鍖栧椤癸紙test_rdp6.cpp 閲嶅娉ㄩ噴�?+ 灏炬崲琛岋級�?- 楠岃瘉鏂瑰紡锛氳瘉鎹?= evidence/interaction-batch/v2/*.log 缁熻琛?+ 鎴浘锛汫UI 浼氳�?Alt+F4 鏀跺畬鏁寸粺璁°�?
### N8-3 鏈嶅姟鍣ㄦā寮忥紙瀹跺涵鐗堣В绂?+ 澶氳繙绋嬬敤鎴凤級璺嚎瀹氭�?[ ]
- [ ] 瀹¤浜у嚭锛氫細璇濆苟鍙戞ā鍨嬬己闄枫€丏esktopSource 鎺у埗鍙版崟鑾蜂笌骞跺彂绔炴€併€佸彲澶嶇敤璧勪骇鐩樼偣銆佲墺2 鏉″疄鏂借矾绾垮姣斻€?- [ ] 瀹氭鍚庢淳鎵ц AI锛圱DD锛夛紝楠屾敹鍚細鈮? 骞跺彂瀹㈡埛绔簰涓嶅共鎵帮紙璧勬簮鎵€鏈夋潈/鍗曞啓鑰咃級銆佹柇杩炴竻鐞嗗箓绛夈€佺湡�?鏈湴鍥炵幆楠岃瘉銆?- 楠岃瘉鏂瑰紡锛氬苟鍙戝洖鐜祴璇曪紙2 瀹㈡埛绔悓鏃舵帴鍏ワ級+ 妗岄潰鏉ユ簮鐪熸満鎶撳彇瀹炶�?+ ctest/Linux 闂ㄧ銆?
### N8-4 鏀跺熬
- [ ] 鐢ㄦ埛鐩�?32bpp 鐢昏川锛坮tsc_gui vs mstsc锛夛紱鎬ц兘鍩哄噯澶嶆祴锛堝悶�?寤惰�?骞跺彂搴︽崲绠楋級锛涘鏄剧ず鍣ㄥ疄缃戙�?
### N8-EXEC-1 瀹氭锛?026-10-28锛岀粍A 鍙屽缁堟姤 v3 鐩栫珷鍚庯級
缁凙锛堢�?ses_e8150e480ffeaYVZn590wi4msC / �?ses_e814fe0b5ffeuO6b2N44YXBEL5�? 杞簰瀹℃敹鏁涳紝涔欑�?v3 涓烘渶缁堝彛寰勶�?
- **S6 鍓创鏉?闃绘�?*锛歴rc/channel/cliprdr_client.cpp:309-316 Start() 鍙戦�?kMonitorReady锛圼MS-RDPECLIP] 2.2.2.2 鏄庡�?Monitor Ready �?server鈫抍lient锛夆�?鏂瑰�?鏃跺簭鍙屽弽�?.3.2.1 搴忓垪搴斾负 鈶爏erver CAPS 鈶erver MONITOR_READY 鈶lient CAPS 鈶lient TEMP_DIR 鈶lient FORMAT_LIST 鈶erver FORMAT_LIST_RESPONSE锛汷nPdu(:91-117) �?kMonitorReady/kFormatListResponse 鍒嗘�?�?瑁佸喅涓嶅彲瑙傛祴锛涘鎴风浠庝笉�?TEMP_DIRECTORY�?- **S3 rdpdr 楂樺嵄锛堝畨鍏�?*锛歋3-7 璺緞绌胯秺 src/channel/rdpdr_client.cpp:333-363锛堟�?.. 娑堣В/瓒婄晫鏍￠獙锛夛紱S3-8 璇荤紦鍐叉棤涓婇�?src/rdpdr/file_system.cpp:171锛堟湇鍔″櫒鍙�?4GiB锛夛紱S3-9 瑕嗙洊涓嶆埅�?file_system.cpp:149-156 + rdpdr_client.cpp:214-215锛涘�?S3-7' DR_CREATE 蹇界�?DesiredAccess锛坮dpdr_client.cpp:213-215锛夛紱S3-2 鍒濆鍖栭『搴忓亸�?MS-RDPEFS锛圕apability Response 鎺ㄨ繜鍒?:153-167锛夛紱S3-4 Device List Remove(0x444D) 鏈疄鐜般€?  - 鐘舵€佹洿鏂帮紙2026-11-07锛屾�?62锛夛細S3-4 宸插疄鐜帮紙RemoveDevice + DR_DEVICELIST_REMOVE 缂栫�?瑙ｆ�?+ M76锛夛紱S3-7/8/9/7' 宸茬敱鍓嶅簭鎵规淇锛坧ath_guard銆乲MaxReadLength銆乼runcate銆乫ile_writable_锛夈�?- **S2 rdpusb 闃绘�?*锛歞rdynvc 鏈姹?main.cpp:161,163)銆乺tsc_urbrdc/rtsc_usb_win32 鏈摼鎺ャ€乁RB 鏁版嵁閫氳矾鍙屽悜涓㈡暟�?rdpusb_client.cpp:350/468-500)銆丼2-11 drdynvc 涓插�?drdynvc_client.cpp:113-119)銆丼2-10 QI/IFACE_RELEASE 缂哄け銆丆ompleteUrb �?hresult=0 涓旇澶囨湭鐭ヤ笉鍙?URBCOMPLETION(:509-542)�?- **S1 Gateway 闃绘�?*锛氶浂鎺ョ嚎 + 鐜版湁瀹炵幇鏄?HTTP CONNECT 浠ｇ悊鑰岄潪 [MS-TSGU] 3.3.5.1 �?RDGSP(401 鎸戞�?TLS/RDG_OUT_DATA)锛汬ost 澶村啓姝昏矾�?gateway.cpp:197)锛沜ookie 纭紪鐮?main.cpp:144)�?- **鍙洊绔?*锛歋4 鎵弿鐮佹湰浣擄紙window_win32.cpp:321-329锛夆渽锛堝悗缁」锛欰ltGr 淇�?鎶戝埗浼?Ctrl+杞彂鍙?Alt 0x38 extended锛汳apVirtualKeyW 杩斿�?0 鏃犲畧鍗紱test_ui.cpp:215-220 early-return 绌鸿窇锛夛紱S5 RDP6 planar 闀滃儚淇�?鉁咃紙涓嶆敼瀹炵幇锛屽彧琛ュ鏁伴珮�?2x2 瀛愰噰鏍峰悜閲忔祴璇曪級�?- **鎵ц椤哄簭纭害�?*锛氣憼S3 瀹夊叏涓夐」蹇呴』鍏堜簬/鍚屾壒浜?rdpdr 鎺ョ嚎锛涒憽S2-11 涓插寘淇蹇呴』涓?S2 鎺ョ嚎鍚屾壒锛涒憿S2-P7(FunctionId 鏈夋�?鍏堝彇璇佸啀鏀癸紱鈶6 �?S4-AltGr 杩涚涓€鎵圭孩鐢ㄤ緥銆?- **鎾ゅ洖鍒ゆ嵁锛堢鎹鏀圭爜�?*锛欰1 DR_OPEN_FILE �?Information 鏄犲皠锛坮dpdr_client.cpp:44-50 姝ｇ‘锛夛紱A2 RIM_EXCHANGE_CAPABILITY_RESPONSE body=8B锛坮dpusb.cpp:63-69 姝ｇ‘锛夛紱A3 鍘熴€孎unctionId 蹇呴�?0x01銆嶃�?- **鍋囩豢娓呭崟 F1-F8**锛歡ateway 20/106 鍏ㄧ豢浣?MockGateway 鍙�?CONNECT 200锛泂ession_info 鏂█纭紪鐮併€屾病鏈夊湪浣跨敤涓€嶏紱test_ui early-return锛況dp6 鍚堟垚娴嬭瘯鑷瘉寮忥紱rdpusb/rdpdr 鍏ㄧ豢浣?GUI 鏈摼鎺ワ紱gateway 娴嬭瘯閾炬帴鍥锯墵鐢熶骇鍥撅紱test_gateway 涓嶆柇瑷�?Host�?
鎵ц鍒嗙粍锛堜簰涓嶅叡浜細璇濓紝鍚勮嚜 TDD锛夛�?
- **EXEC-A锛圫6 鍓创鏉匡級**锛歴rc/channel/cliprdr_client.cpp + include/rtsc/channel/cliprdr_client.h + tests/test_cliprdr.cpp�?- **EXEC-B锛圫3 rdpdr 瀹夊叏涓夐�?DesiredAccess�?*锛歴rc/channel/rdpdr_client.cpp + src/rdpdr/file_system.cpp + 瀵瑰簲娴嬭瘯�?*�?EXEC-A �?C 閲婃斁閰嶉鍚庢淳鍙?*�?- **EXEC-C锛堟湇鍔″櫒 H 绫诲穿婧?DoS�?*锛歴rc/server/server.cpp + include/rtsc/server/server.h + tools/rtsc_server/main.cpp + 鏈嶅姟鍣ㄦ祴璇曘€侶-1 鏃犱笂闄?CS_CORE 瀹介�?16GB 鍒嗛�?+绾跨▼鏃?try/catch(bad_alloc鈫扵erminateProcess 鏉€鍏ㄨ繘绋?锛汬-2 SendFrame y uint16 鍥炵�?server.cpp:1117锛屽疄娴?1400x65535 �?1.07GB 涓旀寰幆)锛汬-3 闆跺鈫抍hunk_row=0鈫抯erver.cpp:1111/:1112 闄ら�?0xC0000094)锛汬-4 浼氳瘽瀵硅薄姘镐笉鍥炴�?鏄庢枃鍑嵁椹荤暀(:1411/:1450)�?- **EXEC-D锛圫2-11 drdynvc 涓插�?+ S4-AltGr + S5 鍚戦噺娴嬭瘯�?*锛氬悗缁壒�?
### N8-EXEC-2 瀹氭锛氭祴璇曠邯寰嬫瑺璐﹂棴鍚堬紙EXEC-D�?閽堝銆屽厛鏀瑰疄鐜般€佸悗閲嶉拤鏈熸湜銆嶇邯寰嬭繚瑙勶紙�?.opencode/discover.md 鍚屾棩鏉＄洰锛変笌缁凙涔欑殑 S5-a/S5-b 瑕佹眰锛?- **D1 鐪熸満鍚戦噺鏂瑰悜鏂�?*锛氫互浠撳簱宸插叆搴撶殑**鐪熸満鎹曡�?*瀛楄妭锛坮dp6 513B / 1320B tile锛夋瀯閫犳柟鍚戞柇瑷€鈥斺€斿厛鏈夋崟鑾峰悜閲忥紝鍐嶅啓鏈熸湜锛涚姝㈢敤涓庡疄鐜板悓婧愮殑鍋囪閫犳祦�?- **D2 濂囬�?+ 2x2 鑹插害瀛愰噰鏍峰悜�?*锛氶拤姝讳寒�?鑹插害涓ゅ钩闈㈣搴忎竴鑷存€т笌 AYCoCg 閲囨牱鍧愭爣锛堝璁¤姹傦紝涓嶆敼瀹炵幇锛夈€?- **D3 鎵弿鐮佹槧灏勫彲娴嬪寲**锛氭�?lParam鈫抯et-1 鎵弿鐮佺殑鏄犲皠鎶戒负鍙崟娴嬬殑绾嚱鏁帮紝琛ョ‘瀹氭€х孩缁跨敤渚嬶紙涓嶄緷璧栦氦浜掓闈級锛屽苟琛?MapVirtualKeyW 杩斿�?0 鐨勫畧鍗紙鍏抽�?S4-b锛夈�?- **D4 璺宠繃璇箟鏄惧紡鍖?*锛歵ests/test_ui.cpp:212-220 �?early-return 鍋囩豢婧愭敼涓烘樉寮忓彲瑙佺殑璺宠繃/澶辫触鍒ゅ畾锛屼笉寰楅潤榛橀€氳繃锛堝叧�?F3锛夈�?- 楠岃瘉鏂瑰紡锛氬叏閮ㄤ负**鍏堢孩鍚庣豢**鐨勭‘瀹氭€х敤渚嬶紙鏃犻渶 GUI/鐪熸満锛夛紱ctest -C Release 鍏ㄧ�?+ build 闆堕敊璇浂璀﹀憡锛�?/S4 鍚庣画椤规嵁姝ゅ瀹＄洊绔犮€?
## N9 闃舵锛氭寜 mstsc 鍑哄巶浜岃繘鍒剁郴缁熸€у榻愶紙鐢ㄦ�?2026-10-28 鎸囦护锛?
**鍘熷�?*锛氳鑼冿紙[MS-RDPBCGR] 绛夛級鍙�?蹇呴』鎬庢牱"�?*寰蒋瀹為檯瀹炵幇鐨勯€夋嫨**锛堟护娉㈠櫒銆佸父閲忋€侀『搴忋€侀粯璁ゅ€笺€侀檷绾ц矾寰勶級鍙兘浠ュ嚭鍘備簩杩涘埗涓哄噯銆傚嚒"鎴戣涓?mstsc �?X"鑰屾棤浜岃繘�?鎶撳寘璇佹嵁鐨勬柇瑷€锛屼竴寰嬭涓虹己闄凤紙宸插彂�?4 娆★細planar 琛屽簭銆乧liprdr 鏂瑰悜銆乨rdynvc �?DATA銆佺缉鏀炬彃鍊硷級銆?
**宸ュ叿閾?*锛歊EA 6.7 + Ghidra 12.1.4锛岀洰鏍?`C:\Windows\System32\mstscax.dll`锛坰ha256 鍓嶇�?d73c76d65721043c锛孭DB mstscax.pdb锛変�?`mstsc.exe`�?,114,112 B锛夈€傝瘉鎹互 REA evidence_id + 鍑芥暟鍦板潃 + 浼唬鐮佺墖娈电暀妗ｏ紝鍙鐜般�?
### 瀵归綈闃熷垪锛堟寜鐢ㄦ埛鍙劅鐭ュ奖鍝嶆帓搴忥級
- [x] **A1 缂╂�?鎻掑�?*锛堝畬鎴?5b1e00a锛涘弻�?+ F1 鏁存暟闄や慨�?+ 鎬ц兘杈炬爣锛夛細浜岃繘鍒朵簨�?1:1 �?BitBlt(SRCCOPY)锛屽叾浣欙紙鍚暣鏁板€嶏級涓€�?StretchBlt + `SetStretchBltMode(4)`(HALFTONE) + `SetBrushOrgEx(0,0)`锛涚姸鎬佹潵鑷睘鎬?`EnableSmartSizing`/`ZoomLevel`(100)銆傚綋鍓嶄唬�?1:1 姝ｇ‘锛?*鏁存暟鍊嶆渶杩戦偦銆侀潪鏁存暟鍊嶅弻绾挎€?*涓庝簩杩涘埗涓嶇銆傚彇璇侊細FUN_18003444c / FUN_180191d30 / FUN_1804cfb98�?- [x] **A2 杈撳叆涓庡揩鎹烽�?*锛堝畬鎴?959aaa7/fb20d65锛涘弻瀹￠┏鍥炲悗淇锛歋AS/Pause/X�?NumLock/capture/鍧愭爣锛夛細`keybd_event` 10 涓皟鐢ㄧ偣銆乣SendInput` 4 涓€乣SetCursorPos` 7 涓€乣MapVirtualKeyW` 126 �?�?閫愪釜瀹氫�?mstsc 鐨勫揩鎹烽敭琛紙Ctrl+Alt+End / Alt+Tab / Win �?/ 杩炴帴鏍?/ 鐒︾偣鍒囨崲锛夛紝鏍稿鎴戜滑鐨?keymap �?AltGr 澶勭悊銆?- [~] **A3 浣嶅浘瑙ｇ爜涓庣粯鍒?*锛坆itmap-evidence 宸插缓锛沺lanar 瑙ｅ帇鍣ㄥ畾浣嶏紱ClearCodec/Progressive 鏆傜�?鏃犳牱鏈彲楠岋級�?2bpp RDP6 planar 宸叉�?FreeRDP 瀵归綈锛涗粛闇€鏍稿�?8/15/16/24bpp銆丅itmap Cache Rev2銆乷rder 寮曟搸锛圧OP3/PatBlt/ScrBlt锛変�?mstsc 瀹為檯璺緞�?- [x] **A4 鍓创鏉?cliprdr**锛坈liprdr-evidence + FILECONTENTS 鏂瑰悜A/B 鍙屽�?d29ec55+b09c4cf锛涙湇鍔″櫒�?ea925c2锛汥ATA_CHANNEL 浜屾湡锛夛細宸叉�?[MS-RDPECLIP] 淇鏂瑰悜/鏃跺簭锛涢渶纭�?mstsc 鍦ㄨ瑙勮寖涔嬪鐨勫疄闄呭亸宸紙灏ゅ�?TempDir銆侀暱鍚嶅崗鍟嗐€佹枃浠跺壀璐存�?CF_HDROP锛夈�?- [x] **A5 闊抽�?rdpsnd**锛坮dpsnd-evidence锛涚湡鏈?server_formats=0=鏈嶅姟鍣ㄧ瓥鐣ラ潪缂洪櫡锛汿SSNDCAPS 闇€鎶撳寘瑁佸喅锛夛細鏍煎紡鍗忓晢榛樿鍊笺€亀ave2銆佽缁冨寘銆佷�?mstsc 鐨勫樊寮傘€?- [x] **A6 鏅鸿兘缂╂斁/鑷€傚�?*锛堣�?FUN_18003444c=闂ㄦ帶缂╂斁锛涘疄鐜?3414ece 鍙屽锛汦nableSmartSizing=0�?:1锛夛細`EnableSmartSizing` 鐨勭‘鍒囪涔夛紙绐楀彛缂╂斁鏃朵繚鎸佺旱妯瘮鐨勬柟寮忋€佷綍鏃剁敤 HALFTONE 鐨勫揩閫熻矾�?FUN_180036ba0锛夈�?- [x] **A7 杩炴帴鏍?鍏ㄥ�?澶氭樉绀哄櫒 UI**锛坢ultimon-ui-evidence锛沵stsc.exe=钖勫３锛涘叏�?澶氬睆宸插疄鐜板弻�?296fcfd锛夛細mstsc.exe 渚х殑绐楀彛绠＄悊�?- [~] **A8 鏈嶅姟鍣ㄦā寮?*锛堣嚜鐮?RdpServer锛氭闈㈡覆鏌撯�?鍓创鏉库湏 澶氫細璇濆苟鍙戔�?rdpdr 鎻℃墜瀹炴柦涓紱涓嶄緷璧?termsrv鈫掑搴増澶╃劧鍙敤锛夛細mstsc 鏃犳湇鍔″櫒瀹炵幇锛屽彟�?termsrv.dll/rdpdd.dll 涓哄彇璇佺洰鏍囷紙鏈樁娈典笉鍋氾級�?  - [~] A8-a 杈撳叆娉ㄥ叆锛圥0锛夛細婊氳疆鍗曚�?9 浣嶄簩琛ョ爜/HWHEEL/clamp 淇鎵ц涓紙round 793锛夛�?
    娉ㄥ叆鍣ㄨ璁＄敱鍙屽鍙栬瘉锛坮ound 793锛宍docs/spec/input-injection-{evidence,seam}.md`锛夛紝榛樿 off + 鏄惧�?`--allow-input`�?
**姣忛」娴佺▼锛堝己鍒讹級**锛氣憼瀹氶棶棰?�?鈶′簩杩涘埗鍙栬瘉锛堝嚱鏁板湴鍧€ + 浼唬鐮?+ 浜ゅ弶浣愯瘉锛夆�?鈶㈠啓鎴愬彲澶嶆牳璇佹嵁鏉＄�?�?鈶ｅ厛鍐欏け璐ユ祴璇曪紙鏈熸湜鍊兼潵鑷憽锛岀姝㈢敤鐢熶骇杈撳嚭褰撴湡鏈涳級�?鈶ゆ渶灏忓疄�?�?鈶ュ弻瀹＄嫭绔嬪楠岋紙鍚彉寮傚弽璇侊級�?鈶︾洊绔犳彁浜ゃ�?
## 銆愮邯寰嬪崌绾с€戝伐绋嬫€ц川 = 閫嗗悜宸ョ▼锛堢敤鎴?2026-10-28 瑁佸畾锛?
- 涓€鍒囧榻愬伐浣滀�?*鍙嶆眹缂栬瘉鎹负鍑?*锛涙棤璇佹嵁鐨勩€屾垜璁や负 mstsc �?X銆嶄竴寰嬭涓虹己闄枫€傝鍒欏叏鏂囪 `.opencode/memory.md` 鍚屾棩鏉＄洰�?- **娴佺▼寮哄埗**锛氬彇璇?�?璇佹嵁鏉＄洰锛坄docs/spec/<area>-evidence.md`锛夆�?鍏堢孩娴嬭瘯锛堟湡鏈涙潵鑷瘉鎹級�?鏈€灏忓疄鐜?�?鍙屽鐙珛澶嶉獙锛堝惈鍙樺紓鍙嶈瘉锛夆�?鐩栫珷鎻愪氦�?- **绂佹�?*锛氭敼瀹炵幇鍚庨噸閽夋湡鏈涳紱鐢ㄧ敓浜ц緭鍑哄綋鏈熸湜锛涘湪娉ㄩ噴鍐欐棤璇佹嵁鐨勩€宮stsc 琛屼负銆嶃€?- **褰撳墠鍙栬瘉鍩虹�?*锛歮stscax.dll d73c76d6鈥︼紱缂╂斁 = HALFTONE锛坄FUN_18003444c`锛夛紱杈撳叆 API 璋冪敤鐐瑰凡璁℃暟寰呭畾浣嶃�?
## 銆愮邯寰嬬敓鏁堛€戞墍鏈夊悗缁壒娆＄殑鍓嶇疆闂紙鐢ㄦ�?2026-10-28�?
- 鎵规寮€宸ュ墠蹇呴』鍏堝湪 `docs/spec/<area>-evidence.md` 钀借瘉鎹�?*娌℃湁璇佹嵁鏂囨。鐨勬壒娆′笉寰楄繘鍏ュ疄�?*�?- 浜や粯鐗╁繀椤诲寘鍚細璇佹嵁寮曠敤锛坄妯″潡!鍑芥暟@鍦板潃` + 鐗囨锛夈€佸厛绾㈡祴璇曪紙鏈熸湜鏉ヨ嚜璇佹嵁锛夈€佸彉寮傚弽璇侊紙鏀瑰洖鏃ц涓哄繀椤昏浆绾級�?- 宸插缓璇佹嵁鏂囨。锛歚docs/spec/scaling-evidence.md`锛圓1 缂╂斁锛夈€乣docs/spec/input-evidence.md`锛圓2 杈撳�?蹇嵎閿級�?宸插缓璇佹嵁鏂囨。锛歜itmap-evidence/cliprdr-evidence/rdpsnd-evidence/smart-sizing-evidence/multimon-ui-evidence/rdpdr-evidence/cliprdr-server-design/rdpdr-server-design銆傚緟寤猴紙闇€鐪熸満鎶撳寘锛夛細cliprdr capset/rdpsnd TSSNDCAPS wire 瑁佸喅銆?
## 鍔熻兘缂哄彛鐩樼偣锛?026-10-28锛屼富浠ｇ悊鍙栬瘉锛?
| 鍔熻�?| 鐘舵�?| 璇佹�?|
|---|---|---|
| 鍓创鏉?cliprdr | �?瀹㈡埛绔?鏈嶅姟鍣?| 宸插叆搴?|
| 闊抽�?rdpsnd | �?瀹㈡埛绔?鏈嶅姟鍣?| 9b1ecbf |
| 椹卞姩鍣?rdpdr | �?瀹㈡埛绔?opt-in)+鏈嶅姟鍣ㄨ矾绾緼寮傛寮曟搸 | bd44d52, 3290402 |
| 澶氭樉绀哄櫒 | �?宸叉帴绾匡紙`--multimon` + 姣忔樉绀哄櫒绐楀�?+ span�?| main.cpp:487-501 |
| RAIL | �?宸叉帴绾匡紙`--rail` + SetRailSender + StartRailChannel�?| main.cpp:460-476 |
| **USB rdpusb** | �?**瀹屽叏鏈帴�?* | `src/channel/rdpusb_client.cpp` 浠呰嚜韬紩鐢紱`tools/`銆乣src/client/` 闆跺紩鐢?|
| Gateway | 鈿狅�?�?HTTP CONNECT 浠ｇ悊锛岄潪 [MS-TSGU] RDGSP | `src/proto/gateway.cpp:220` "CONNECT ... HTTP/1.1" |

### USB 宸茬煡缂洪櫡锛圢8-EXEC-1 瀹氭�?S2 闃绘柇椤癸紝寰呭鏍革級
1. drdynvc 鏈姹傦紙`main.cpp:161,163` 閫氶亾鍒楄〃鏃犲姩鎬侀€氶亾璇锋眰�?2. `rtsc_urbrdc`/`rtsc_usb_win32` 鏈摼鎺ュ埌 GUI
3. URB 鏁版嵁閫氳矾鍙屽悜涓㈡暟鎹紙`rdpusb_client.cpp:350,468-500`�?4. drdynvc 涓插寘锛坄drdynvc_client.cpp:113-119`�?5. QI/IFACE_RELEASE 缂哄け锛�?-10�?6. `CompleteUrb` �?`hresult=0` 涓旇澶囨湭鐭ヤ笉鍙?URBCOMPLETION锛坄:509-542`�?
### USB 鎵规杩涘睍�?026-10-28锛岀�?26-729杞�?

**宸插畾妗堝苟宸叉帴绾?*锛堟湭鎻愪氦锛岀瓑鍙岀珷锛夛細drdynvc 闈欐€侀€氶亾璇锋眰 + ChannelIdForName + RegisterChannel + DrdynvcClient + RdpUsbClient + CreateWin32Enumerator锛汣Make �?rtsc_urbrdc/rtsc_usb_win32锛沗RTSC_REDIRECT_USB` 瀹夊叏闂ㄦ帶锛堥粯璁ょ┖=涓嶉噸瀹氬悜锛夈€?
**绗懁姝ラ獙璇佹姄鍒?2 椤归樆鏂?FAIL锛堝潎宸?web/婧愮爜鏍稿疄�?*�?- FAIL-1 `drdynvc_client.cpp:74-90`锛欳REATE_RSP �?NUL 鍚嶅瓧瀹氱晫锛涜�?2.2.2.2 �?ChannelName锛堝彧鏈?ChannelId+CreationStatus 4B锛夆�?鎹嗙粦鏃剁浜屾潯涓㈠け锛涘崟娴嬬敤閿欒甯冨眬鍋囩豢銆?- FAIL-2 `usb_win32.cpp:235-236`锛欳ontrol OUT 鍙浂鍒濆�?buffer锛宍input` 鏈嫹鍏?�?鍙戝叏闆惰浇鑽凤紙Bulk OUT `:279` 姝ｇ‘锛夈€?
**P2 鍚屾�?*锛欳APS 瀹氱晫鎸夌増鏈紙V2/3 PriorityCharge锛夈€乣RTSC_REDIRECT_USB` 绌烘椂浠嶅箍�?drdynvc 闈欐€侀€氶亾銆?
**鐪熸満鏈獙璇?*锛歐indows RDS + USB 瀹炰綋璁惧鍙屽�?I/O锛堥渶鐢ㄦ埛鐜锛夈€?
## USB 鎵规锛?026-10-28锛夊悗缁緟鍔炴竻鍗?
### P2锛堟灦鏋勭骇锛岄渶鏂板鍥炶皟锛?- **AddDevice 寮傛鍙嶉缂哄�?*锛歚RdpUsbClient::AddDevice` 杩斿�?true 鍙唬琛ㄦ湰�?Open + �?ADD_VIRTUAL_CHANNEL + 鏈�?CreateChannel锛涙湇鍔″櫒鎷掔粷璁惧�?DVC create/ADD_DEVICE 鏃惰鏁颁笉鍥炴�?�?闅愮鏂囨鍙兘铏氶珮銆備慨澶嶉渶 `RdpUsbClient` 澧炲�?create 澶辫�?close 鍥炶皟锛坄OnChannelCreated` �?status!=0 鏃跺洖璋?provider锛夛紝GUI 渚ф嵁姝や慨姝ｃ€俧ails-closed锛屾棤鎺堟潈鍚庢灉銆?- **DVC create 澶辫触涓嶅彲鎭㈠�?*锛歚drdynvc_client.cpp` �?`pending_` 鍚庝笉鍐嶉噸璇曪紝id 姘镐箙涓嶅彲鐢紙璁捐鏄庣‘鍙�?涓嶆偓鎸?锛涘闇€鎭㈠闇€鍔犻€€閬块噸璇曪級�?
### P3锛堝姛鑳藉畬鏁村害锛岄潪闃绘柇锛?- 澶嶅悎璁惧锛歚usb_win32.cpp:158` �?`WinUsb_Initialize` �?interface 0锛岀�?`WinUsb_GetAssociatedInterface`
- [x] `kIoControl`/`kInternalIoControl` 瀹屾垚甯э紙鎵?31锛歚usb::UsbDevice::IoControl`
      + `RdpUsbClient::HandleIoControl`锛屾�?[MS-RDPEUSB] 2.2.6.3/2.2.7.1 �?      IOCONTROL_COMPLETION锛岃秴闄愮粓�?DVC锛汳45 绾㈢豢璇侊級
- [x] 鎺у埗�?URB 鍚堟�?setup packet锛堟�?32锛欴escriptor/GetStatus/GetConfiguration/
      GetInterface锛涙�?33锛歋ET_FEATURE_TO_DEVICE + VendorOrClass 鏂瑰悜浣嶏紱
      �?[MS-RDPEUSB] 2.2.9.9-2.2.9.14 + FreeRDP 浜ゅ弶渚濇嵁锛汳46/M47 绾㈢豢璇侊級
- 鐑彃鎷?RemoveDevice 鏈洃娴?- 鍚屾�?WinUSB 闃诲娑堟伅�?- Isoch 浼犺緭鏃犲疄�?- `hresult` �?0锛坰tatus 宸插�?ts_urb_result.usbd_status�?- [x] NoAck 鎶戝埗琛ュ叏甯э紙�?30锛歔MS-RDPEUSB] 2.2.9.1.1锛宍HandleTransferOut` 妫€�?      `ts_urb.header.no_ack`锛宍no_ack_urb_count()` 璇婃柇锛�?4 绾㈢豢璇侊級
- `SelectInterface` 鏈嶅姟鍣ㄨ�?alt-setting 涓嶅湪琛ㄥ唴 �?kInvalidParameter

### W5 鏈獙璇侊紙闇€鐪熸満�?- Windows RDS + USB 瀹炰綋璁惧鍙屽�?I/O 闂�?
- 鎷斿�?�?RETRACT �?閫氶亾鍏抽棴 �?璁惧绉婚櫎
- mstsc 浜掗€氾紙鏈嶅姟鍣ㄦ瘡杩涚▼鑷�?RSA锛岄渶鎵嬪姩淇′换�?
### 鍏朵粬鍔熻兘缂哄彛锛堝叏灞€鐩樼偣锛?- **Gateway**锛氬綋鍓嶆槸 HTTP CONNECT 浠ｇ悊锛岄潪 [MS-TSGU] 3.3.5.1 RDGSP锛岄浂鎺ョ嚎锛堥渶瀹屾暣瀹炵幇锛?
### 瀹¤鍙戠幇锛堜箼绗竴杞紝寰呯敳浜ゅ弶楠岃瘉鍚庡畾妗堬�?

**P1**
1. `gateway.cpp:263` Host 澶村啓鎴愯矾�?`/remoteDesktopGateway/`锛堝簲涓?authority锛夈�?2. SOAP Body �?`<CreateTunnel>` 鍖呰锛坄gateway.cpp:324-328`锛夈�?3. 澶撮儴鏂瑰悜鎬ч敊璇細`RDG-Correlation-Id`/`RDG-User-Id` �?OUT-only锛屽綋鍓嶆棤鏉′欢鍐欙紙`:270-273`锛夈�?4. `Content-Length: 0`锛坄:268`锛変�?OUT 閫氶�?chunked 娴佸紡浣撶煕鐩俱�?5. **chunked 瑙ｇ爜瀹屽叏缂哄け**锛坄gateway_transport.cpp:279-293` Read 鍘熸牱娉勬祦锛夆�?鎺ョ湡缃戝叧蹇呭潖銆?6. 璇佹嵁澶村叏闆嗙己澶憋紙Diagnostics/AppBuild/Generation/ChannelBind/Auth-Scheme/LB cookie/remotappRetryMode锛夈�?
**P2**
7. `o.method` 鏃犻粯璁ゅ€硷紙`gateway.h:143`锛夈�?8. `parse_www_authenticate`锛坄gateway.cpp:280-302`锛変笉鏀寔澶氭寫鎴?澶氬弬鏁般€?9. UDP 搴忓�?2^32 鍥炵粫璇垽锛坄gateway_transport.cpp:72-73,104`锛夈�?10. `UdpSyn::parse` SYNEX 鎺㈡�?`remaining>=4` 灏鹃儴姝т箟锛坄gateway.cpp:448`锛夈�?
**P3**
11. 鐣稿�?datagram �?绔嬪嵆鏂繛锛坄gateway_transport.cpp:113-114/78`锛夈�?12. FEC 浣嶅�?FIN 甯ф湭澶勭悊銆?13. `MultitransportResponse` 瀛楁搴?UNVERIFIED�?
**瀹夊�?*
- S1/S2/S4 閫氳繃銆?- **S3锛圥1 鎺ュ叆瀹夊叏锛?*锛歍LS 榛樿�?`kTofu`锛坄tls.h:118`锛夛紱缃戝叧鑷涓嬮�?MITM 绐楀彛锛沗kInsecure` �?CredSSP step5 鏄庢枃瀵嗙爜锛坄credssp.cpp:391`锛夈€傞渶缃戝叧涓撳睘绛栫暐锛坘Strict / pinned SPKI / 鐢ㄦ埛纭锛夈�?- S5锛歋OAP �?XML 杞箟锛坄gateway.cpp:320-326`锛夆�?閰嶇疆娉ㄥ叆闈�?
**UDP 姝ｇ‘鎬?*
- **C1锛圥1 涓㈠抚锛屽凡鏍稿疄锛?*锛歚gateway_transport.cpp:126-128` 鍗曞�?stash 鏃犳潯浠惰�?+ `:111` 姣忓抚绔嬪嵆 ACK �?鏈秷璐瑰抚姘镐箙涓㈠け銆俙receive_window_size=64` 涓庡疄鐜扮紦�?1 涓嶇銆?- C2锛欰CK 涓庤秴鏃跺悓�?0锛坄:29-31`锛夎涔夊け鐪熴�?- C3锛氶噸鍙戝鐢ㄥ師瀛楄妭姝ｇ‘銆?
**瀹炴柦椋庨櫓锛堝弻閫氶亾�?ByteTransport�?*
- `Client::Connect/Pump/SendPdu` 鍚冨�?`Transport&` �?闇€鑷畾涔?`RdgByteTransport`�?- RDGSP 鍚岃繛鎺ヤ笂�?涓嬭浜ら敊锛岄渶鑷畾涔夊鐢紙鍚﹀垯鍐欑瓑璇绘帓绌烘閿侊級銆?- `Client::Connect` �?30s锛坄client.cpp:136`�? 鎻℃墜鍦ㄦ瀯閫犲唴 �?鍐荤�?GUI 娑堟伅娉点€?- `ConnectionDriver` 鐘舵€佹満涓嶅彲閲嶅叆锛坄connection_driver.cpp:35-41`锛夆�?鏂嚎蹇呴』閲嶅缓锛沗GatewayTunnel` �?`inner_` 寮曠敤鏃犳墍鏈夋潈鏃犻噸寤鸿矾寰勩€?
---

# 褰撳墠鐘舵€侊紙2026-10-31�?
## 宸插叆搴擄紙Gateway + TLS 瀹夊叏锛?| 鎻愪�?| 鍐呭�?|
|---|---|
| `5a361e0` | Gateway RDGSP 闃舵�?1锛堝崗璁眰锛氬ご閮?chunked/鐘舵€佹槧灏?澶氭寫鎴?UDP�?|
| `fce4ac4` | TLS 璇佷功绛栫暐鐪熸鐢熸晥锛圫Channel DEFERRED + �?涓绘満�?pin锛汷penSSL kTofu+pin 瀵归綈锛況tsc_connect/bench 榛樿�?kStrict�?|
| `ae3f08a` | Gateway RDGSP 闃舵�?2锛堝弻杩炴帴 RdgspTransport + RFC6455 + TlsByteTransport 淇�?+ GUI 鎺ョ嚎锛?|
| `f213457` | Linux 闂ㄧ棣栨閫氳繃鐨?9 澶勭Щ妞嶄慨澶?|
| `a2cfebe` | OpenSSL kTofu+pin 琛屼负楠岃瘉 + `kCertRejected` 鏄犲皠淇 |
| `9791fc4` | UDP 娴嬭瘯鏁版嵁绔炰�?+ 鍩哄噯棰勭畻浣欓噺淇 |

## 楠屾敹鐜扮姸
- **Windows**锛氭瀯寤?0 err/0 warn�?W4 /WX锛夛紱`ctest` **62/62**
- **Linux**锛圵SL Ubuntu 24.04锛実++ 13.3锛孫penSSL 3.0.13锛夛細鏋勫缓 0 err�?Werror锛夛紱`ctest` **61/61**
- 鎬ц兘�?920x1080锛夛細瑙ｇ爜 109-200 fps锛涚鍒扮 **193.5 fps**�?.168 ms锛夛紱CPU 100%锛堝崟鏍搁ケ鍜岋�?
- 鏈嶅姟鍣ㄦā寮忥細**8 浼氳瘽骞跺彂鍘嬪姏娴嬭瘯閫氳�?*锛坄server_multisession` 7 tests/184 checks�?
## 宸插畬鎴愶細OpenSSL 鍚庣�?server 瑙掕壊锛?4cf12b�?Linux �?
tsc_server 鐜板彲鎻愪緵 TLS/CredSSP銆傛湰鎵逛慨�?3 �?P0�?1. **D1** Handshake �?consumed 璇箟閿欒锛堟ā�?SSPI EXTRA锛孫penSSL EXTRA �?0锛夆�?閲嶆斁鍚岃�?�?**AES-GCM nonce 閲嶇�?*
2. **drain 闂ㄦ帶姝婚攣**锛歱ending_cipher_ 涓虹┖鏃惰烦�?drain �?鍚堟鐨?CredSSP NEGOTIATE 婊炵暀 �?瀹㈡埛绔瓑 CHALLENGE銆佹湇鍔＄绛夊瓧鑺?3. **server 瑙掕壊缂哄け**锛歍LS_client_method 鏃犳潯浠?�?Linux 鏈嶅姟鍣ㄥ彧鑳借蛋 Standard RDP Security

瀹炵幇瑕佺偣锛欰2 杩涚▼绾т复鏃?RSA-2048 鑷锛坈all_once锛屽彧缂撳瓨 DER 瀛楄妭锛? B 鍙�?PEM 灞傦�?
Local* �?i2d_X509 / X509_PUBKEY_get0_param锛堢鍥哄畾鍋忕Щ锛夛紱policy 鏍￠獙浠?kClient�?娴嬭瘯锛?ls_openssl 16/134銆乻erver_security 8/67锛涘彉寮?4/4 + 鍙屽鍚?2 椤圭嫭绔嬪鐜般�?
## 寰呭鐞?
### ~~P0 鈥斺�?D1 鐨勮€﹀悎闂~~ 宸蹭慨锛?4cf12b�?server_security_layer.cpp:194 �?security_layer.cpp:244 �?drain 宸茬Щ�?if锛涗繚鐣?kNeedMoreInput break�?P0 鍥炲綊鐢ㄤ緥 	ls_server_regression_coalesced_first_record_no_stall 閿佸眰闆嗘垚�?openssl_server_coalesced_final_flight_plus_first_record 閿佸悗绔绾︼紙鍙樺紓璇佹槑涓ゅ眰鍒嗙鎴愮珛锛夈�?娈嬬暀 P3锛歴ecurity_layer.cpp:321 DriveEuar �?drain 浠嶉棬鎺э紝浣?EUAR �?step5 鍚庣嫭绔嬫秷鎭紝鏃犳閿佽矾寰勩€?
### ~~涓绘満鍚嶇‖鍖?+ Sec-WebSocket-Accept~~ 宸蹭慨锛�?07d03e`�?- `DnsNameMatches` 灏剧偣褰掍竴 + 缁撴瀯鎷?`*.com` + ccSLD 琛�?47 鏉★級鎷?`*.co.uk`锛涙帰閽?9/9 PASS锛堝�?4 FAIL 鍏ㄨ浆缁匡級�?- WebSocket 101 涓夋潯浠舵牎�?+ key 鐢熷懡鍛ㄦ湡鎵撻�?+ 401 鍒锋柊锛汻FC 瀹樻柟鏍蜂緥閿佸畾銆?- 涓ゅ悗绔獙璇佸悕缁熶竴锛涗袱澶勫崟渚у樊寮傦紙ccSLD / 灏剧偣锛夊弻绔敞閲娿€?
### P3锛堣褰曪紝鏈慨锛?- ccSLD 琛ㄤ�?*鎵嬪伐缁存姢鐨勭畝鍖栭泦**锛堥潪鍏?PSL锛夛紝婕忛」鍒欏叕鍏卞悗缂€閫氶厤浠嶅彲鑳借繃锛堝凡娉ㄩ噴�?- OpenSSL 鍚庣鏈紩�?ccSLD 妫€鏌ワ紙`*.co.uk` �?Linux 浠嶈繃锛汼Channel 鏇翠弗锛屽畨鍏ㄦ柟鍚戞纭�?
- IDN/punycode 褰掍竴鏈仛锛堝亣闃存€э�?
- `0x6a4`/`0x6a6` 寮傚€煎満�?UNVERIFIED
- USB锛歅2 AddDevice 寮傛鍙嶉锛汸3 澶嶅悎璁惧/kIoControl/鎺у埗 URB 鍚堟�?鐑彃鎷?Isoch/hresult/NoAck

### W5锛堥渶鐪熸満�?- �?RD Gateway�?00 vs 101 浜掗€氥€佷細璇濊秴鏃惰�?
- USB 瀹炰綋璁惧鍙屽�?I/O锛涢┍鍔ㄥ櫒閲嶅畾鍚戯紱闊抽�?
- SChannel 鑷璇佷功浣嶆暟锛?39B DER 鎺ㄦ�?RSA-1024锛屾湭鐩存帴鎺㈡祴锛?- `kTofu` �?pin 鐨勪富鏈哄悕琛屼负锛圫Channel deferred 鍙兘闄勫甫鑷�?SPN 鏍￠獙锛屾柟鍚戜繚瀹堬�?

## 宸蹭綔搴熺殑鏃х粨�?- ~~鍗曡繛鎺ュ璺鐢▇~ �?鍙岃繛鎺ワ紙`gateway-stage2-evidence.md` �?0�?- ~~闇€鑷畾涔?`RdgByteTransport`~~ �?璺�?A'锛堝�?Transport 澶栬�?+ 鍐呴儴鍙岃繛鎺ワ�?
- ~~TLS 榛樿�?kTofu 瀹夊叏~~ �?SChannel 涓夌瓥鐣ュ叏闆舵牎楠岋紙宸蹭慨锛宍fce4ac4`�?- ~~鎸夋姤閿欐枃鏈帹澶撮儴鏂瑰悜~~ �?`gateway-header-direction-ruling.md`

## 缂洪櫡锛�? 绾у姛鑳界己鍙ｏ紝2026-10-31 �?48杞級锛氭湇鍔″櫒妯″紡銆屽彧鑳界湅涓嶈兘鎿嶄綔�?
**鐥囩�?*锛歚rtsc_server` 鑳藉悜瀹㈡埛绔帹閫佹闈㈠抚锛圙DI 鎹曡�?�?缂栫�?�?鍙戦€侊級锛屼絾**杩滅▼鐢ㄦ埛鐨勯敭榧犳棤娉曟敞鍏ユ湰鍦版闈?*�?�?瀹為檯涓嶅彲鐢ㄤ綔杩滅▼妗岄潰锛堝彧鑳藉�?灞忓箷鐩存挱"锛夈�?
**璇佹嵁锛�?�?*
1. `[BASH: grep 'SendInput|keybd_event|mouse_event|SetCursorPos' src/ include/ tools/]` �?4 鍛戒腑锛?   **鍏ㄩ儴鏄鎴风渚?*�?   - `src/client/client.cpp:267` `Client::SendInput(...)`锛堟妸鏈湴杈撳叆鍙戠粰杩滅�?   - `include/rtsc/client/client.h:95` 鍚屼笂澹版槑
   - `tools/rtsc_gui/main.cpp:1186,1190` 璋冪敤涓婅堪瀹㈡埛绔嚱�?   �?**鏈嶅姟鍣ㄤ晶璋冪�?Win32 娉ㄥ�?API 鐨勬鏁?= 0**
2. `[READ:tools/rtsc_server/main.cpp:453-463]` 鍞竴鐨?`SetInputCallback` 鐢熶骇璋冪敤**鍙啓鏃ュ織**�?   ```cpp
   server.SetInputCallback([&log](const rtsc::server::InputEvent& ev) {
       ... log.line(std::string("session active: ") + kind + " event forwarded");
   });
   ```
   娉ㄩ噴杩樻槑�?鏄細璇濆埌�?active 闃舵鐨勮瘉�?鈥斺€斿嵆瀹冭褰撲綔**鎺㈤�?鏃ュ�?*鐢紝涓嶆槸鍔熻兘瀹炵幇銆?3. `[READ:include/rtsc/server/server.h:191-224]` `InputEvent` 缁撴瀯锛坘Key/kMouse/kWheel/kSync/kUnicode
   + scancode/unicode/button/wheel_delta/sync_flags锛変�?`InputCallback` seam **宸插氨缁?*�?   �?缂哄彛涓嶅湪鍗忚瑙ｆ瀽灞傦紝�?*鏈€鍚庝竴姝?娉ㄥ叆鏈湴妗岄潰"**瀹屽叏娌″啓�?
**褰卞�?*
- 鐩爣鏄庣‘瑕佹眰"鎺ㄨ�?RDP 鏈嶅姟鍣ㄦā寮忥紙瀹跺涵鐗堣В绂併€佸杩滅▼鐢ㄦ埛�?鈥斺€旇緭鍏ユ敞鍏ユ槸鍙敤鎬х殑**瀹氫箟鎬у墠鎻?*�?  涓嶆槸澧炲己椤广�?- 澶氫細璇濓紙8 浼氳瘽骞跺彂宸查€氳繃锛夊湪鏃犺緭鍏ユ椂鍙�?8 涓彧璇婚暅鍍忋�?
**涓轰粈涔堟鍓嶆病琚彂�?*
- `server_multisession` 鍘嬪姏娴嬭瘯鍙獙璇?*骞跺彂姝ｇ‘鎬т笌闅旂**锛堝壀璐存澘銆佸抚鍒嗗彂锛夛紝
  杈撳叆鍥炶皟鍦ㄦ祴璇曢噷鍙柇瑷�?鏀跺埌浜嬩�?锛屼粠鏈柇瑷€"妗岄潰鐪熺殑琚搷浣?�?- 娴嬭瘯鍥哄寲�?callback 琚皟鐢?= 鍔熻兘姝ｅ父"鐨勫亣璁撅紙鍚屽瀷瀹舵棌锛氭祴璇曞浐鍖栫己闄锋柟鍚戯級�?
**寰呭�?*锛氭�?W11 鍙屽璁¤璁¤緭鍏ユ敞鍏ユ柟妗堬紙Win32 `SendInput` 璇箟銆佹壂鎻忕爜鏄犲皠銆佺粷�?鐩稿鍧愭爣�?澶氫細璇濇椂鐨勬闈㈠綊灞炪€乁IPI/鏉冮檺鎻愬崌杈撳叆銆丆trl+Alt+Del 鐗逛緥锛夈�?
---

# 杈撳叆娉ㄥ叆鎵规锛坮ound 793 鏂板锛�?�?
## 鐜扮姸璇佹嵁
- 鏈嶅姟鍣ㄤ晶 Win32 娉ㄥ叆璋冪敤 = 0锛沗SetInputCallback` 鍙啓鏃ュ織锛坄tools/rtsc_server/main.cpp:453-463`锛夈�?- 瑙ｇ爜缂洪櫡宸插畾妗堬紙`docs/spec/input-injection-evidence.md` 498 �?+ `input-injection-seam.md` 382 琛岋級锛?  P-1 HWHEEL 涓㈠純銆�?2 婊氳疆鍗曚綅銆丳-3 鐩稿绉诲姩銆丳-4 骞诲奖鎸夐敭锛坄server.cpp:1610-1621` 鍥炶皟鍓嶇疆缂洪櫡锛夈€?  P-5 move/release 姝т箟 + 娴嬭瘯鍥哄寲锛坄tests/test_server.cpp:695-703`锛夈€丳-6 EXTENDEDKEY �?0xE0�?  P-9 鏈箍鍛?`INPUT_FLAG_FASTPATH_INPUT2 0x0020`銆丳-10 鎱㈣矾寰?`0x1C` 闈欓粯涓㈠純
  锛坄server.cpp:1479-1521` �?RefreshRect/SuppressOutput锛屼富浠ｇ悊宸插鏍革級銆丳-11 鏈�?eventCode 涓嶆柇杩炪€?  P-12 `session_id=0` 鏃犳硶褰掑睘锛坄server.cpp:1843/1962`锛夈�?
## 鍒嗘壒锛堟瘡鎵圭嫭绔?TDD + 鍙屽澶嶉獙 + 鍙樺紓锛?- [ ] �?1 鍗忚瀹屾暣鎬э細P-1..P-6銆丳-11锛堢紪鐮?瑙ｇ�?+ 鏂█璇箟锛涙粴杞儴鍒嗗凡�?round 793 钀藉湴�?- [ ] �?2 capability 涓庢參璺緞锛歅-9�?x0020锛夈€丳-10�?x1C 鎱㈣矾寰勮緭鍏ヨВ鐮侊�?
- [x] �?3 娉ㄥ叆鍣ㄩ鏋讹細`InputSink` + 鍗曞伐浣滅嚎绋嬮槦鍒?+ `--allow-input` 榛樿�?off +
      鎷掔粷缁勫悎锛坄--no-enhanced`/`--allow-any-credentials`�? `ReleaseSession` �?keyup +
      绾嚱鏁?`Translate(InputEvent, InjectGeometry) -> PlatformInput`锛堜笉寮?windows.h�?- [ ] �?4 鐪熸満楠岃瘉锛歎IPI 钀界偣銆佸浼氳瘽銆佸畨鍏ㄦ闈€丳ause銆乲Sync銆丏PI/澶氬睆锛圲NVERIFIED 娓呭崟锛?## 杈撳叆娉ㄥ叆鎵规杩涘睍锛坮ound 800-801�?- [x] �?1 鍗忚瀹屾暣鎬?P-3/P-4/P-5/P-6/P-11 �?`e0bee4b`
- [x] �?2 瀹㈡埛绔粴杞垏鍧?N1/N2/N3/N6 �?`10b3b20`
- [x] �?3 鎱㈣矾寰?0x1C + 鑳藉姏浣?0x0008/0x0020 �?`10b3b20`
- [x] �?5 鍒囧潡涓婇檺鍙娴?�?`e6c4ad7`
- [x] �?4 娉ㄥ叆鍣ㄩ鏋讹紙DesktopInputSink锛岄粯璁?off銆佸嵄闄╃粍�?EXIT=2锛夆�?`afb2a69`
- [x] �?6 F-1 鎱㈣矾寰?MOUSEREL 瑙ｇ爜锛坄server.cpp:1972-1999`�?/ F-4 闃熷垪纭笂闄愶紙`desktop_input_win32.cpp:102`�?/ F-5 Stats / F-6 last_move_sent_锛坄desktop_input.h:91-104`�?      / F-7 SetInputSink 鏃跺簭娉ㄩ噴淇锛堟壒79 `e82d3c9`�?/ GAP�?numberEvents 璁℃暟锛坄ParseInputEvents` 閫愪簨浠?`count` 寰幆锛宍server.cpp:1908`�?/ GAP�?was_share_data 鐧藉悕鍗曪紙`server.cpp:1788` `!was_share_data` fail-closed�?- [x] �?7锛堢�? 鏂板彂鐜帮級锛氣�?`scancode==0` 鏄犲皠灞傝繃婊わ紙`desktop_input_map.cpp:75`锛夛紱鈶?sink鈫攕erver 闆嗘垚娴嬭瘯锛坄test_server.cpp` 杈撳叆浜嬩欢鐢ㄤ緥锛夛紱�?`max_input_sessions=1` 鍗曚細璇濇帶鍒剁绾︼紙`server.cpp:830-897`锛宍ServerConfig::max_input_sessions` 闂�?
- [ ] 鐪熸満楠岃瘉锛氭寜 `docs/spec/input-injection-real-machine-checklist.md` 閫愰」锛圲IPI/澶氫細璇?SAS/Pause/澶氬睆锛?## �?9 璁捐瀹氭锛堥檺娴佷笌鍙娴嬶紝round 805 棰勫啓锛?> 鐩殑锛氭妸 `docs/spec/input-injection-seam.md` �? 鐨勯檺娴佽姹傝惤鍒板疄鐜帮紝骞舵秷闄ゆ枃妗ｆ紓绉汇�?
### 闄愭祦锛堜护鐗屾《锛屾敞鍏ュ櫒鍐呴儴锛屽�?worker 绾跨▼鎵ц锛?- 鍗曚細璇濓細`400 evt/s`锛屾《瀹归�?`800`�?s 绐佸彂锛夈€?- 鍏ㄥ眬锛�?000 evt/s`锛屾《瀹归�?`2000`�?- 瓒呴檺锛?*涓㈠純璇ヤ簨浠跺苟璁℃暟**锛坄InputStats.dropped_rate_limited`锛夛紝涓嶆帓闃熴€佷笉鏂繛銆佷笉鎵撴棩蹇楁瘡浜嬩欢�?  �?5s 闄愭祦绐楀彛鏈€澶氫竴�?WARN锛堝鐢ㄧ幇�?5s 闄愭祦鏃ュ織鏈哄埗锛夈€?- 渚嬪锛?*閲婃斁绫讳簨浠讹紙keyup / 鎸夐�?up锛変笉鍙楅檺�?*锛堜�?F1 鍚岀悊锛氫涪閲婃斁姣斾涪鎸変笅鍗遍櫓锛夈�?- 璁℃暟鍣細`InputStats { injected, dropped_queue_full, dropped_rate_limited, send_failures }`�?  `RdpServer::input_dropped_count()` 姹囨€伙紙鍙€夛級�?- 鍙娴嬶細鍚姩琛屾墦�?`input=on|off input_max_sessions=N`锛涜繍琛屾湡姣忕鏈€澶氫竴�?lease-denied 姹囨�?  锛坄input_lease_denied_count()` 宸叉湁锛屾敼涓哄惎鍔ㄥ悗鍛ㄦ湡鎬ф墦鍗版垨棣栨鎷掔粷鏃舵墦鍗颁竴�?+ 璁℃暟锛夈€?
### 鏂囨。鍥炲啓锛坄docs/spec/input-injection-seam.md`�?- �?.5 闃熷垪锛氳蒋涓婇�?256锛堥┍閫愭渶鏃хЩ鍔級/ 纭笂闄?1024锛堟棤鍙┍閫愭椂涓㈤潪閲婃斁浜嬩欢骞惰鏁帮級/
  閲婃斁浜嬩欢姘镐笉琚槦鍒椾笂闄愪涪寮冦�?- �?.3锛歚kMouseRel` **宸蹭笂閫?*锛坄Kind::kMouseRel`锛夛紝v1 娉ㄥ叆鍣ㄤ笉娉ㄥ叆锛堢浉瀵圭Щ鍔ㄥ彈鍔犻€熸薄鏌擄級锛?  `kSync` 涓嶆敞鍏ャ€?- �?.4锛氶檺娴佷笌鍛婅鎸夋湰鑺傚疄鐜帮紙鑻ュ疄鐜颁笌鏈畾妗堟湁鍋忓樊锛屼互浠ｇ�?娴嬭瘯涓哄噯骞跺洖鍐欐湰鏂囦欢锛夈€?## �?11 瀹氭锛堝�?G �?E7 + E1-T锛宺ound 815 棰勫啓锛?> 鑼冨洿锛氫粎鏂囨�?娉ㄩ噴涓?1 鏉℃祴璇曪紝**涓嶅姩浜у搧閫昏緫**锛圙 宸插�?E1/E5/E6 PASS锛夈�?
### 鏂囨�?娉ㄩ噴锛? 澶勶�?
1. `docs/spec/input-injection-seam.md:137` �?`src/server/desktop_input_win32.cpp:26-27`�?   宄板€间笂鐣屽繀椤诲啓鍏ㄤ袱娈碉�?
   - 瀵圭鍙叆闃熶簨浠讹細`peak(queue) �?kHardQueueLimit + |pressed|@楗卞�?= 1024 + 515 = 1539`
   - **鍚堟�?up**锛歚AppendReleasesLocked`锛坄win32.cpp:232-254`锛夋�?`pressed` 鐩存帹銆佷笉鍙楅槦鍒椾笂闄愶�?
     �?purge 淇濈暀 `synthetic`锛坄307-315`锛夆�?杩藉�?`+ �?浼氳�?|pressed| �?浼氳瘽鏁?�?515`
   - 鏄庣�?涓嶅緱璇讳綔鐬椂涓嶅彉�?锛堥噴鏀惧悗 queue=1534 / pressed=0 鐨勬帰閽堜簨瀹烇級銆?2. `include/rtsc/server/desktop_input.h:41-43`锛歚dropped_queue_full` 瀹氫箟琛?**浼氳瘽缁撴潫�?purge 鐨勬帓闃熼�?*"
   锛坄win32.cpp:310` 璺緞锛夛紝鍚﹀垯璇昏鏁板櫒鐨勪汉浼氫互涓哄彧缁熻纭檺涓㈠純銆?3. `seam.md:168`�?閫€鍑哄墠缁堝€?闄愬畾涓?*姝ｅ父閫€鍑?*锛坄--seconds` 鍒版�?/ `--once`锛夛�?
   鏃犵晫妯″紡�?SIGINT 澶勭悊锛坄main.cpp:713-722`锛夆�?蹇呴』鍐欐槑"Ctrl+C 涓嶆墦鍗?final"�?4. `seam.md:170`锛氬�?Inject 杩斿�?false"锛坄Inject` �?void锛宍desktop_input.h:71`锛夈�?
### 娴嬭瘯锛�?-T 缂哄彛锛?鏂板�?`desktop_input_rate_limit_held_release_keeps_token`�?- 缁欏畾锛氫細璇濊€楀敖鍒颁粎�?1 浠ょ墝锛?99 presses锛宐urst 800�?- 褰擄細鍙?100 �?**held** up锛堝厛鎸変笅鍐嶆姮璧凤級
- 鍒欙細鍏ㄩ儴鏀捐�?`dropped_delta == 0`�?*涓斾繚鐣欑殑 1 浠ょ墝浠嶅彲�?*锛堜笅涓€娆?press 鏀捐�?- 鍙樺�?mutC锛坔eld up 璞佸厤浣嗘墸浠ょ墝锛夊繀椤讳娇璇ョ敤渚嬭浆绾€?
### 楠屾�?
- `cmake --build build --config Release` 0 err 0 warn
- `ctest --test-dir build -C Release` 鐙�?63/63
- mutC �?�?鎭㈠缁?+ `Get-FileHash` 鍙岃�?
- 鏂囨。涓庝唬鐮侀€愭潯瀵圭収锛岀姝繚鐣欎换浣?鏂囨。璇?X銆佷唬鐮佹槸 Y"鐨勫彞�?## �?17 瀹氭锛坮ound 833 棰勫啓锛夛細kSync 缁堟�?PAUSE 绐楀�?+ seam.md 鍏ㄦ枃閲嶅啓
### A. 浠ｇ爜锛? �?+ 1 娴嬭瘯锛?瀹¤ K �?.3 瑙傚療锛歚PauseSequenceFilter::ShouldDrop` 鍙鐞?`kKey`锛宍kSync` 涓嶆�?`ctrl_armed_`
�?"E1 �?SYNC �?NumLock tap" 鏁寸粍琚悶銆傛�?P-7 璇�?`kSync` = 鎸夐敭鐘舵€侀噸缃紝搴旇浣滃簭鍒楃粓姝€?- `include/rtsc/server/desktop_input_map.h:92` 涔嬪悗鍔狅細
  `if (ev.kind == InputEvent::Kind::kSync) { ctrl_armed_ = false; return false; }`
- 娴嬭瘯锛歚desktop_input_pause_window_closed_by_sync` 鈥斺�?armed 鍚庡�?kSync锛屽啀�?NumLock tap �?tap 浜у嚭 2 涓姩浣?  锛堝彉寮傦細鍒犳帀璇ュ垎鏀?�?绾級銆?
### B. 鏂囨。锛坄docs/spec/input-injection-seam.md` 鍏ㄦ枃瀵硅处鍚庨噸鍐欙�?
渚濇�?`docs/spec/input-batch12-review-I.md`�?8 鏉″け鏁堝紩鐢ㄦ竻鍗曪級涓庡悗缁悇鎵硅繘灞曪�?
1. �? 缁撹杩囨湡锛圥 椤圭姸鎬侊級�?鎸夊綋鍓嶅疄鐜伴噸鍐欑姸鎬佽〃銆?2. �?.3/�?.4 鎺ュ彛鍚嶆暣浣撳け鏁?�?鏀逛负瀹為檯鍚嶇О锛歚DesktopInputSink`锛坄include/rtsc/server/desktop_input.h`锛夈�?   `desktop_input_map.{h,cpp}`銆乣MakeWin32DesktopInputSink()`銆乣Shutdown()`�?   �?`InputSink`/`input_inject*.h`/`CreatePlatformInputSink`/`ReleaseAll`�?3. �?.3 �?�?.6 �?`Inject` 杩斿洖鍊艰嚜鐩哥煕鐩?�?缁熶竴涓?**void**�?4. �?.7 �?2 鏉★紙鍑犱綍锛変繚鎸?OPEN锛屽苟鍐欐槑瀹炴祴閿欎綅鐐癸細鏃?origin銆佹�?`VIRTUALDESK`銆乣--monitor N` 瀛愮煩褰€?5. �?.8 Win32 缂哄彛娓呭崟�?*宸查儴鍒嗛棴�?*锛坄RTSC_DESKTOP_INPUT_TESTING` 娴嬭瘯缂濆凡瑕嗙�?N-1/N-2锛夛紝鏀逛负鐜扮姸鎻忚堪�?6. �?.3 闄愭祦锛氳�?`held_release` 璇箟銆乣kGlobalBurst=2000` 鐨勭悊鐢便€乣release_failures` 璁℃暟銆?7. �? P-1鈥-12 鐘舵€佸垪鎸夊疄鐜版洿鏂帮紙P-1/P-2/P-3瑙ｇ�?P-4/P-5/P-6/P-9/P-10 宸蹭慨锛�?7/P-8/P-11 淇濇寔锛夈€?8. �?.1 T 琛ㄦ寜瀹炵幇淇锛圱4 涓偣鏈熸湜銆乀6 鍑犱綍涓嶅彲�?涓嶄骇鍑恒€乀10 闆舵粴杞?涓嶄骇鍑恒€乀15 Pause=鏁村簭鍒椾笉娉ㄥ叆锛夈€?9. �?.4 鍙樺紓琛?M1-M6 鏍囨�?鏈夌湡瀹炵敤渚?鏃犺鐩?�?10. �? 杩藉姞銆屼笌�?鍚勮疆瀹¤鐨勬敹鏁涜褰曘€嶏紙H/I/K/J 鐨勭粨璁轰笌澶勭疆锛夈€?11. 鍏ㄦ枃琛屽彿寮曠敤閲嶆柊鏍稿锛堢姝繚鐣欏け鏁堣鍙凤紱鏃犳硶纭畾鐨勮鍙峰畞鍙啓绗﹀彿鍚嶄笉鍐欒鍙凤級�?
### 楠屾�?
- 浠ｇ爜锛歜uild 0/0锛涗袱濂椾欢 `0 failing`�?*涓嶉�?checks �?*锛岃�?memory �?74 鏉★級锛沜test 鐙�?63/63锛涘彉寮?1 涓�?�?+ 鍝堝�?
- 鏂囨。锛氫笌浠ｇ爜閫愭潯瀵圭収锛岄€愰」鍦ㄦ姤鍛婁腑鍒楀�?鏂囨。鏂█ �?浠ｇ爜浜嬪疄"
## �?20 鑼冨洿锛坮ound 840锛夛細搂1.7 �?2 鏉°€屽嚑浣曟潵鑷崗鍟嗗昂瀵歌€岄潪鎹曡幏鐭╁舰銆?### 鐜扮姸锛堜富浠ｇ悊鍙栬瘉�?- `include/rtsc/server/desktop_input.h:31-34` `InjectGeometry { uint16_t width, height; }` 鈥斺�?**鍙湁鍗忓晢 framebuffer 灏哄锛屾棤 origin銆佹棤铏氭嫙妗岄潰鑼冨洿**
- `src/server/server.cpp:1324` `inject_geometry_ = InjectGeometry{desktop_width_, desktop_height_}`锛堝崗鍟嗗苟閽冲埗鍚庣殑灏哄锛?- `src/server/desktop_input_win32.cpp:518-522` `BuildNative` 鎭掑�?`MOUSEEVENTF_MOVE|ABSOLUTE|VIRTUALDESK`
- 鎹曡幏渚?`MakeGdiDesktopSource(monitor_index, x, y, width, height)`锛坄include/rtsc/server/desktop_gdi.h:40-42`锛夋敮鎸?鍗曟樉绀哄櫒 + 瀛愮煩褰?锛屽苟鎶婅鐭╁�?*缂╂�?*鍒板崗鍟嗗嚑�?### 缂洪�?
`--monitor N`锛堟垨瀛愮煩褰㈡崟鑾凤級鏃讹細瀹㈡埛绔潗鏍囦�?鎹曡幏鐭╁舰"涓哄煙锛屾敞鍏ュ嵈鎸?鏁翠釜铏氭嫙妗岄�?褰掍竴鍖?�?**鎸囬拡鏁翠綋鍋忕Щ/缂╂斁閿?*锛堥粯璁?`--monitor -1` 鍏ㄨ櫄鎷熸闈㈡椂鎵嶅锛夈�?### 鐩爣濂戠害锛堟墽琛?AI 闇€�?MS 鏂囨。鏍″噯鍚庣‘璁わ級
`InjectGeometry` 蹇呴』鑳借〃杈撅細鈶犳崟鑾风煩褰㈠�?*铏氭嫙妗岄潰鍧愭�?*涓�?`origin_x/origin_y` 鈶℃崟鑾风煩褰㈠昂�?鈶㈣櫄鎷熸闈㈡€昏寖鍥?鈶ｆ槸鍚︿娇�?`VIRTUALDESK`銆傚綊涓€鍖栧垎涓ゆ锛歠ramebuffer 鍧愭�?�?鎹曡幏鐭╁舰鍍忕�?�?铏氭嫙妗岄潰褰掍竴鍖?0..65535�?### 浜や粯瑕佹眰
1. 鍏堢�?璁捐�?+ 瑙勮寖渚濇嵁"锛坄MOUSEINPUT`/`MOUSEEVENTF_VIRTUALDESK` 鍘熸�?+ 鎴愮啛瀹炵幇浜ゅ弶锛夛紝鍐嶅姩�?2. TDD锛氬厛鍐?鍗曟樉绀哄櫒 + origin 鍋忕Щ + 缂╂�?鐨勫缁勭敤渚嬶紙鍚?1:1�?x銆乷rigin 闈為浂銆佽櫄鎷熸闈㈠灞忥�?
3. `DesktopSource` 闇€鑳芥姤鍛婃崟鑾风煩褰紙鏂板鍙€夋帴鍙ｆ垨宸ュ巶杩斿洖鍊硷級锛屾湇鍔＄鎹濉?`InjectGeometry`
4. 鍙樺紓锛氣憼蹇界�?origin 鈶″拷鐣ヨ櫄鎷熸闈㈣寖鍥?鈶㈡亽鍙?涓嶅�?VIRTUALDESK 鈥斺�?鍚勫繀�?5. 鐪熸満椤癸紙`--monitor N` 钀界偣锛変�?UNVERIFIED锛屽啓鍏ユ竻�?## �?22 瀹氭锛坮ound 851锛孧/N 鏀舵暃 + 涓讳唬鐞嗚鍐筹�?

### 璁捐渚濇嵁
- `docs/spec/input-geometry-design-M.md`锛圡 淇鐗堬紝寰呭叾淇畬 �?/�?.3/�?.1 涓夊锛?- `docs/spec/input-geometry-design-N.md`锛圢 浜ゅ弶瀹¤�?- `docs/spec/input-geometry-probe-evidence.md`锛堜富浠ｇ悊鐙珛鎺㈤拡锛屽惈鐪熷疄搴撳鐜帮級

### 宸插畾妗堬紙涓嶅彲鍐嶆敼锛岄櫎闈炴柊璇佹嵁锛?1. **閲囨牱鐩镐綅**锛歚fb �?capture` �?*涓績閲囨牱**
   `lx = min(cw-1, ((2*fx+1)*cw) / (2*fbw))`锛坕nt64锛宖loor�?2. **鍒嗘�?*锛歚capture �?wire` �?*娣峰悎寮?*
   `nx = (rx >= dw-1) ? 65535 : min(65535, ceil(rx*65536/dw))`
3. **瀛楁�?*锛歚InjectGeometry{ width, height, InjectRect capture, InjectRect desktop, bool mapped, bool pixels_are_physical }`
4. **fail-closed**锛歚!mapped` �?`!pixels_are_physical` �?涓㈠�?`kMouseMove`锛堟寜閽?婊氳�?閿洏涓嶅彈褰卞搷锛?5. **flags**锛歚MOUSEEVENTF_MOVE|ABSOLUTE|VIRTUALDESK` 涓嶅�?

### 楠屾敹鍒ゆ嵁锛堟墽琛?AI 蹇呴』閫愭潯缁欏嚭璇佹嵁�?- [x] `TranslateInput(ev(640,512), InjectGeometry{1280,1024, capture{1920,0,1280,1024}, desktop{0,0,3200,1024}, mapped=true, pixels_are_physical=true})`
      �?`n=(52429,32768)`锛屾�?`floor(n*3200/65536)` 钀?`(2560,512)`
- [x] 1:1 璺緞锛坈apture==desktop==fb锛変笌鐜扮姸閫愮偣涓€鑷达紙鍥炲綊锛?- [x] `w=1280, rel=1` �?`n=52`锛堟�?M5/M5b�?- [x] `rel=w-1` �?`n=65535`锛堟湯鍍忕礌绔偣锛?- [x] `mapped=false` / `pixels_are_physical=false` �?�?`kMouseMove`锛屼絾鎸夐挳浠嶄骇鍑?- [x] `desktop_gdi.cpp` �?`SetProcessDpiAwarenessContext` 杩斿洖鍊间笉鍐嶄涪寮冿紝�?      `pixels_are_physical = (SM_CXSCREEN/SM_CYSCREEN == DESKTOPHORZRES/VERTRES)`
- [x] 鍏ㄩ�?ctest 63/63銆乣/W4 /WX` 闆惰鍛?- [x] 鍙樺紓锛氭敼鍧忎腑蹇冮噰�?/ 鏀瑰潖鏈儚绱犵壒�?/ 鏀瑰潖 fail-closed锛屽悇鑷繀椤昏浆绾?
      [batch76 review] All boxes above were already IMPLEMENTED; none was
      unchecked for missing code. Evidence map:
        cross-monitor -> tests/test_desktop_input.cpp:353 _cross_monitor
                         (n=(52429,32768), decodes back to (2560,512))
        1:1           -> :416 _one_to_one_is_identity
        n=52          -> :441 _normalizes_against_extent
        65535         -> :460 _last_pixel_is_65535
        trust bits    -> :732 _requires_trusted_geometry (move dropped,
                         button still injected)
        DPI           -> src/server/desktop_gdi.cpp:77-86
                         EnablePerMonitorDpiAwareness returns whether the
                         PROCESS is per-monitor, not whether this call won.
      METRIC CORRECTION: the implementation uses SM_CXSCREEN/SM_CYSCREEN
      (src/server/desktop_gdi.cpp:172-183), NOT the virtual-screen metrics:
      the desktop DC reports the PRIMARY monitor, so comparing against the
      virtual screen would report not-physical on every multi-monitor host.
      ctest: currently 69/69 (not 63), /W4 /WX clean.

### 鏄庣‘涓嶅仛
- 涓嶅�?DPI 鏁板€煎瓧娈点€佷笉�?`use_virtual_desk`
- 涓嶆�?`tests/test_desktop_input.cpp:272-279` 鐨勬棦鏈夋柇瑷€
- 鐪熸満钀界偣锛圲1/U2/U4-U9锛変笉鍦ㄦ湰鎵归獙鏀惰寖鍥达紝鏍囨敞 UNVERIFIED

## 銆愬綊妗ｅ帇缂╋細鎵?23 / �?24 娓呭崟锛堝師 161 琛岋紝宸插畬鎴愰」锛夈€?
### �?23锛堟彁浜?`12a9348`�?4 椤瑰叏閮ㄨ惤鍦板苟楠屾敹�?- �?8 椤癸細`dropped_unmapped` 鎺ユ棩蹇椼€乣RecordingInputSink` 鍏ㄥ瓧娈点€乣desktop` 璐熷師鐐圭敤渚嬨�?  `AbsoluteMoveMappable` �?capture鈯哾esktop �?�?5536銆乣IsInjectable(ev,g)` 鍑犱綍闂ㄦ�?  淇杩囨椂娉ㄩ噴銆�?鏂囨。鍚屾銆乸lan 鏀瑰垽璁板綍銆?- 杩藉�?6 椤癸紙鍙屽 P/Q 绛惧瓧鍚庯級�?*H1 閲嶅啓缁撴瀯瀹堝崼涓鸿�?seam**锛堝垹璇绘簮鐮併€乣MetricSource` 娉ㄥ叆锛夈€?  **H2 鎺ョ嚎鍥涘瓧�?+ `Geometry()` 璋冪敤璁℃暟**銆丮5 鍥涘瑕嗙洊锛坈ap<fb 涓嬮噰鏍?/ 鍐呴儴鍍忕礌 / y 杞磋В�?/ 绋犲瘑琛級�?  M6 `dropped_unmapped` 璇箟锛堜笉鍙岃銆佷笉杩囪锛夈€�? 鍒犻�?鍙栫绾﹀娴?鎵胯銆?- 鎴戜翰娴嬶細17 鍙樺紓涓噸�?H1 鍙樺�?�?`:346/:349` 绾紱绋犲瘑琛ㄤ�?�? oracle 涓€鑷淬�?
### �?24锛堟彁浜?`fa79fec`�? 椤瑰叏閮ㄨ惤鍦板苟楠屾敹�?- R1 宸ュ巶鎺ョ嚎锛堟�?`AssembleGdiDesktopSource` 鍏辩�?+ `MakeGdiDesktopSourceWithMetrics`�?- R2/R4/R5 鏂囨。淇锛圡 �?.4 钀界偣銆伮?0 涓ゆ暟瀛椼€佸洓澶勭姸鎬佽繃鏈燂級
- R3 鏃ュ織楠屾敹鍘绘枃鏈尮閰嶏紙`FormatInputStats`/`InputStatsChanged` 绾嚱鏁?+ �?TU�?- R6 H2 鎺ョ�?y 杞寸敤闈為浂寮傚�?- S1 鍙娴嬪洖褰掞紙`DesktopInputSink::NoteUnmappableMove`�?- S2 涓夊杈圭晫锛坈apture.x=1 / capture.height=0 / desktop.height=65536�?- S3 娓呯悊锛堝垹 `MakeWin32MetricSource` 涓庝袱澶勮繃�?`RTSC_SOURCE_DIR`�?- 鎴戜翰娴嬶細鍐崇瓥鏀?VIRTUALSCREEN �?`:392` 绾紙姝ゅ墠鍋囩豢锛夛紱desktop.right 鏀?CY �?3 failing�?
**R7 [Low路璇氬疄鐧昏] host �?`main.cpp` 璋冪敤鐐逛粛鏃犺涓烘祴�?*
�?24 鎶婃棩蹇楄鏋勯€犳娊鎴愮函鍑芥�?`FormatInputStats` / `InputStatsChanged`锛坄src/server/desktop_input_stats.cpp`锛夛�?
娴嬭瘯鍙獙�?*绾嚱鏁?*銆俙tests/test_desktop_input.cpp` 閲屽師鏉ラ偅鏉¤婧愮爜鏂囨湰鐨勫涓绘祴璇曞凡鎸?R3 鍒犻櫎銆?�?�?`tools/rtsc_server/main.cpp:611/616` 涓嶅啀璋冪敤杩欎袱涓嚱鏁帮紝**娌℃湁浠讳綍娴嬭瘯浼氱孩**�?杩欐槸绗?35 渚嬶紙seam 椤荤粡瑁呴厤鐐硅鐩栵級�?host 灞傜殑鍚屽瀷娈嬬暀�?**涓轰綍鏈疆涓嶄�?*锛歚rtsc_server_host.exe --once` 瀹炴祴浼?*闃诲绛夊緟瀹㈡埛绔?*锛坄[BASH] 瓒呮�?120s 鏃犺緭鍑篳锛夛紝
瑕佽蛋鍒?stats 琛岄渶瑕佹ā鎷熷畬�?RDP 浼氳瘽锛涚幇�?ctest 娌℃湁璺?host 鍙墽琛屾枃浠剁殑鐢ㄤ緥�?**澶勭�?*锛氬凡鎶婂畠涓嬫矇涓?*鐪熸満楠屾敹椤?*锛坄input-injection-real-machine-checklist.md` �?0 鏂板涓ゆ潯�?`input_dropped_unmapped` 蹇呴』鎵撳嵃銆佹湭鎸佺绾︿細璇濅篃蹇呴』璁℃暟锛夈€俇NVERIFIED 淇濈暀�?**鑻ュ皢鏉ヨ鑷姩鍖?*锛氬姞涓€鏉?ctest 鍚�?host + 鐢ㄦ祴璇曞鎴风寤轰細璇濆啀鏂�?stdout�?鎴栨�?`LogInputStats` 鐨勫弬鏁颁粠 `InputStats` 鏀逛负鍙敞鍏ョ殑杈撳嚭鍥炶皟锛坰ink锛夛紝鍦ㄥ崟娴嬮噷鎹曡幏�?
## 銆愬綊妗ｅ帇缂╋細鎵?25 / �?26锛堝�?70 琛岋紝宸插畬鎴愰」锛夈€?
### �?25锛坄dab111d`锛夆€斺�?闂�?R7 �?瑁呴厤鐐?閮ㄥ�?
鏂板�?`tests/host_cli_check.cmake`锛坄cmake -P` + `execute_process`锛岃法骞冲彴锛夛�? �?CASE�?`help` / `refuse_no_enhanced` / `refuse_any_credentials` / `acknowledged_start` / `stats_line`�?`--port 0` 閬胯绔彛锛�?-seconds 1` �?host 鑷閫€鍑猴紙鏃犲鍎匡級�?鍙樺�?`main.cpp:611`鈫抈log.line(reason)` �?**鍙�?`host_cli_stats_line` �?*�?鎷掔粷璺緞 `return 2`鈫抈0` �?涓や�?`refuse_*` 绾€傞娆¤鐩栧涓荤殑鍚姩瀹夊叏闂搞€?
### �?26锛坄2dfedac`锛夆€斺�?瀹¤ T/U 涔濋」鏀跺彛
| �?| 鍐呭�?| 鍙樺紓璇佹嵁 |
|---|---|---|
| F1 | 瑁呴厤鍐呮墍�?SM_* 璧版敞鍏?`metrics`锛屽垹闄ゅ叏灞€ `Metric()` | `desktop.right`鈫抈SM_CXSCREEN` �?�?|
| F2锛堣繑宸ワ級 | 鏂板�?`MakeGdiDesktopSourceWithDpiProbe`锛岀敓浜у叆鍙ｅ彉涓€琛岃兌姘?| 瑁呴厤蹇界暐 probe �?�?:561/:571 |
| F3 | 闆舵爣蹇椾綅鎸囬拡浜嬩欢鐢ㄤ�?| �?`ev.is_move` �?绾紱鍒?`ev.button==0` �?缁匡紙鍐椾綑宸叉敞鏄庯級 |
| F4/U-7 | checklist 涓冧釜璁℃暟锛泂eam.md 涓冨瓧娈佃�?+ `InjectGeometry` 2�? 瀛楁�?| grep 1:1 |
| U-1 | `InputStatsChanged` 涓冨瓧娈?*鍙屽�?* | `!=`鈫抈<` �?�?8 �?|
| U-2 | `FormatInputStats` 鏁磋鐩哥瓑锛堥攣椤哄簭�?| 鏁存鎹綅 �?�?|
| U-3 | `reason==nullptr` 鍓嶇紑鏂█ | 鍥為€€�?`"none"` �?�?|
| U-4 | `FakeMetrics` �?`virtual_x/y` + 闈為浂鍘熺偣鏂�?| `desktop.left=0` �?�?|
| T 鏂板彂鐜?| 鍑犱綍鐢ㄤ緥 `nullptr` �?SKIP 鏀?`CHECK` | seam �?nullptr �?�?3 tests |

**鍏抽敭鏁欒锛坉iscover �?38�?*锛氭垜棣栫増 F2 �?`String.Replace` 鎵撳湪涓€涓嚭�?2 娆＄殑瀛楃涓蹭笂�?鐢熶骇鍏ュ彛�?seam 琚悓鏃舵敼鎺夛紝`:461` 鍙樼孩琚�?鐢熶骇鍏ュ彛宸茶鐩?銆傚璁?U �?13/73 鍏ㄧ豢鎺ㄧ炕鎴戯�?
鍗曠偣瀹氫綅閲嶈窇纭�?**U 瀵广€佹垜閿?*�?## �?27/27b/28锛坮ound 868-869锛屾彁浜?`2ebac6d` / `db5f764` / `1da9e67`�?
### �?27 鈥斺�?R7 瀹夸富璋冪敤鐐归棴鍚堬紙`2ebac6d`�?**鎺ㄥ�?*锛氬師闇€姹?鍙湪璁℃暟鍙樺寲鏃舵墦�?瀵艰�?*绌洪棽瀹夸富姘歌繙涓嶆墦鍗颁换�?periodic �?*鈥斺€旇繖鏈韩鏄繍缁寸己鍙ｃ�?璁╅娆￠噰鏍锋棤鏉′欢鎵撳嵃鍩虹嚎锛屾棦琛ヤ笂鍙鎬э紝鍙堜娇璋冪敤鐐瑰彲�?`--seconds` 瑙傛祴銆?**涓嶉渶瑕?* env 闂ㄦ�?sink銆佺敓浜у悗鍙浛鎹㈠悗绔€佸畨鍏ㄨ瘎瀹★紙杩欐槸瀹¤ U 鏂规�? 鐨勪唬浠凤級�?`PeriodicInputStatsLine(const InputStats*, ...)`锛歚nullptr` = 鏃犲熀绾垮繀鎵撳嵃銆?
### �?27b 鈥斺�?鑷鍒ゆ嵁鐩插尯锛坄db5f764`锛宒iscover �?40�?`--seconds 7` 鑰岄噰鏍烽棿�?5 s �?绐楀彛鍙湁 1 娆￠噰鏍凤紝"鎵撳嵃涓€娆?�?姣忔鎵撳嵃"瑙傛祴鐩稿悓�?鍒峰睆鍙樺紓涓嬬敤渚?*浠嶇�?*銆備慨锛�?-seconds 12` + `execute_process TIMEOUT 10�?5`�?
### �?28 鈥斺�?瀹¤ W �?D1/D2锛坄1da9e67`锛宒iscover �?41�?**D1 [涓璢 鍋囨祴璇?*锛氬熀绾胯鍙柇瑷€"闈炵�?+ 鍓嶇�?锛屽す鍏?`base` �?0 �?`MUT-D1 = FormatInputStats("periodic", InputStats{})` �?**68 tests/13912 checks 鍏ㄧ�?*锛堟垜澶嶇幇锛夈�?淇細`base.injected=7 / dropped_unmapped=5`锛堜袱涓?*涓嶅�?*闈為浂鍊硷級+ 鏂█涓よ€呭嚭鐜板湪鍩虹嚎�?�?鍚屼竴鍙樺紓 **�?:1820/:1821**�?**D2 [浣嶿** `--once` 鍙�?`log_input_stats("final")`锛宑hecklist:91 琛ユ�?�?--seconds/鏃犵晫妯″紡"�?
### 鍙樺紓鐭╅樀锛堝叏閮ㄥ疄娴嬶�?
| 鍙樺�?| 缁撴�?|
|---|---|
| �?`log_input_stats_if_changed()` 璋冪�?| �?`host_cli_periodic_stats_line` �?|
| lambda 鏁翠�?`return;` | 鍚屼笂绾?|
| 鎭掍�?nullptr | �?|
| `printed==nullptr` 杩旂�?| `desktop_input` + `host_cli` 鍙岀�?|
| �?`printed_input_valid = true`锛堝埛灞忥級 | 12s 绐楀彛涓嬬孩 `found 2`�?s �?*鏇惧亣缁?* |
| 鍩虹嚎鎵撳嵃 `InputStats{}`锛圖1�?| 淇鍓嶅叏缁匡紱淇鍚庣�?:1820/:1821 |

### 楠岃�?
鏋勫�?exit 0 / 鍏被璇婃柇�?0锛沗ctest -j1` **69/69, 0 failed**�?7.98s锛夛紱`MUT-` 娈嬬暀 0�?
### OPEN / UNVERIFIED
- Linux �?`host_cli_*` 瀹炶�?**UNVERIFIED**锛氬叏閲忔瀯寤鸿 `server.cpp` 鏃㈡�?`-Werror=reorder` 闃绘�?
  �?*闈炴湰鎵瑰紩�?*锛屽睘鐙珛缂洪櫡锛岃涓嬶級銆?- 鐪熸満 U1/U2/U4鈥揢9銆乣--monitor N` 钀界偣銆佺湡�?mstsc 杩炲叆鏃剁殑 periodic 鍙樺寲琛岋細**UNVERIFIED**�?
### 鏂板彂鐜帮紙寰呯珛椤癸紝闈炴湰鎵瑰紩鍏ワ�?
`src/server/server.cpp` 鍦ㄩ�?MSVC/�?Windows 鏋勫缓涓嬪瓨�?`-Werror=reorder` 鎶ラ敊锛?闃绘�?Linux 鍏ㄩ噺鏋勫缓�?ctest锛屼粠鑰屾棤娉曢獙璇?`host_cli_*` �?Linux 鐨勮涓恒€?
## �?30/31锛坮ound 870-871锛屾彁浜?`bc8e41f` / `62eaf2c`锛夆€斺�?鍙屽鏀跺彛锛屽凡闂悎

### �?29锛坄bc8e41f`锛夆€斺�?瀹¤ W �?B1/D1e
**B1 鏄垜鍦ㄦ壒 28 寮曞叆鐨勫垽鎹洖褰?*锛氱敤琛岀储寮曞垏鐗囬噸寤虹敤渚嬫椂鍒犳帀�?change 鍒嗘敮鐨?`CHECK(line.find("input_dropped_unmapped=3")...)` 涓旀湭琛ョ瓑浠风墿銆?`MUT-B1`锛坈hange 鍒嗘敮鎵撳嵃鏃у揩鐓э級鍦ㄤ慨澶嶅墠 **68 tests/13912 checks 鍏ㄧ�?*�?鍚屼竴鍙樺紓�?`db5f764` 涓嬫槸绾㈢殑锛坉iscover �?42锛夈�?淇锛氳�?`input_injected=8` / `input_dropped_unmapped=3` 瀛楅潰閲?+ `line == FormatInputStats("periodic", moved)`�?D1e锛氬熀绾垮す鍏锋敼涓冨瓧娈典簰寮傞潪闆讹紙11..17�? 鏁磋鐩哥瓑 + 涓冩潯瀛楅潰閲忋€?
### �?30/31锛坄62eaf2c`锛夆€斺�?verify.ps1 鏈烘闂ㄨ嚜韬亣缁匡紙discover �?43�?鏂板�?鍙樺紓娈嬬暀�?�?B2 绫讳簨鏁呫€傞鐗堢�?`StartsWith('//'|'#'|'*'|'/*')` 璞佸�?浠呮敞閲?�?�?C++ �?`// log(); // MUT-X`锛堟敞閲婃帀鐨勮皟鐢級銆乣#define X 1 /* MUT-X */`銆乣*p=5; // MUT-X`
鍏ㄦ槸浠ｇ爜鍗磋鏀捐�? 琛屽す鍏峰彧�?1 鏉★級銆傝€岃繖姝ｆ�?B2 娈嬬暀鐨勫舰鎬侊紙`:714` 鏄函娉ㄩ噴琛岋級銆?淇锛?*闆惰眮鍏?*锛堜换浣曞懡涓嵆澶辫触�? `git -C $root`锛圖3�? `--untracked`锛圖4�?
鏍￠獙閫€鍑虹爜 `>1`锛圖6�? 娉ㄩ噴鍐欐槑鑼冨洿渚濇嵁锛圖7�? 鍘绘帀娴嬭瘯娉ㄩ噴閲岀殑鍙樺紓鍚嶅瓧闈㈤噺�?
### 鍙樺紓鐭╅樀锛堝叏閮ㄥ疄娴嬶�?
| 鍙樺�?/ 鍦烘�?| 缁撴�?|
|---|---|
| `MUT-B1` change 鍒嗘敮鎵撳嵃鏃у揩�?| �?:1846/:1847/:1848 |
| `MUT-D1` 鍩虹嚎鎵撳嵃�?0 | �?:1825-1832�? checks�?|
| `MUT-D1e` 鍗曞瓧娈靛綊�?/ queue-rate 鎹�?| �?|
| 闂�? 琛屽彉寮傚す鍏凤紙澶栭儴 CWD + 鏈窡韪級 | 3 鏉″叏鎶ワ紝EXIT=1锛堟棫闂ㄥ彧�?1 鏉★�?|
| 闂細骞插噣浠撳簱锛堜粠 `C:\Windows` 璺戯�?| `passed`, EXIT=0 |
| 闂細闈炰粨搴撹矾寰?| `git grep` 128 �?闂ㄦ姤閿欓€€鍑?1 |
| 闂細`MUT-V27ONCE` 閲囨牱绉诲嚭寰�?| `stats_line` 绾紙`must_not_have`�?|

### 楠岃�?
鏋勫�?exit 0 / 鍏被璇婃柇�?0锛沗ctest -j1` **69/69, 0 failed**�?2.21s锛夛�?
鍏ㄤ�?`MUT-` 娈嬬暀 **0**锛堝惈娉ㄩ噴锛夛紱`main.cpp` blob �?HEAD 閫愬瓧鑺備竴鑷淬�?鍙屽�?W/V 鐙珛澶嶇幇骞朵竴鑷?**PASS锛堟彁浜ょ骇�?*锛屼袱瑙掕壊�?`delete` 瑙ｆ暎銆?
### 鐧诲綍鐨勯槻澶嶅彂鏈哄埗
`verify.ps1` 鐜版湁棰勬闂細`git -C <repo> grep -n --untracked 'MUT-' -- src include tools tests`�?浠讳綍鍛戒腑鍗冲け璐ワ紝骞舵牎楠?git 閫€鍑虹爜锛?=鏃犲尮閰嶅睘姝ｅ父锛?1=澶辫触锛夈€?## �?32/33锛坮ound 872锛屾彁浜?`150a6ea` / `22876f2`锛夆€斺�?Linux gate 棣栨鐪熸璺戦�?
### 杞姌鐐癸細UNVERIFIED 琚綋鎴?鏃犻渶楠岃瘉"
姝ゅ墠澶氳疆�?Linux 璁颁�?UNVERIFIED锛堢悊鐢憋細"�?`server.cpp` 鏃㈡�?`-Werror=reorder` 闃绘柇锛岄潪鏈壒寮曞叆"锛夛�?
**浠庢湭瀹為檯鎵ц杩?gate**銆傛湰杞墽琛屽彂鐜?`FAILED_COUNT=4`锛屽疄闄?**5 涓敊璇?*锛屽叾涓?**2 涓湪鐢熶骇浠ｇ�?*�?
### �?32锛坄150a6ea`锛夆€斺�?5 涓法骞冲彴鐪熼敊璇?| # | 浣嶇�?| 閿欒�?| 淇�?|
|---|---|---|---|
| 1 | `src/server/server.cpp:1400` | `InjectGeometry{w,h}` 鍙垵濮嬪寲�?2 鎴愬�?�?`-Wmissing-field-initializers` | 鏀归€愬瓧娈佃祴鍊硷紙`= InjectGeometry{}` 鍚庨€愰」璁撅級 |
| 2 | `src/server/server.cpp:715` | 鍒濆鍖栧垪琛ㄩ『搴?�?鎴愬憳澹版槑椤哄�?�?`-Wreorder` | 鎸夊０鏄庡簭閲嶆帓锛坄input_lease_` 鎻愬埌鍓嶏級 |
| 3 | `tests/test_desktop_input.cpp` �? | 2 鍙傝仛鍚堝垵濮嬪�?| 鏂板�?`PartialGeometry(w,h)`锛堝彧璁?span锛宍mapped` 淇濇�?false�?|
| 4 | `tests/test_desktop_input.cpp:108` | `WaitUntil` 鍦ㄩ�?Win32 鏋勫缓鏈娇�?�?`-Wunused-function` | �?`RTSC_DESKTOP_INPUT_TESTING` 鍥翠綇瀹氫�?|
| 5 | `tools/rtsc_server/main.cpp:593` | switch �?`kMouseRel` �?`-Wswitch` | �?case |
| 6 | `tests/test_server_security.cpp` | `!defined(_WIN32)` 瀹堝�?OpenSSL锛屼�?`RTSC_TLS_OPENSSL` 榛樿�?OFF �?`undefined reference to SSL_*` | 鏀逛负 `#if defined(RTSC_TLS_OPENSSL)` |

**鍙樺紓楠岃瘉**锛歚inject_geometry_.width` 鏀瑰彇 `desktop_height_` �?�?`:4099` / `:4491`锛堝€兼柇瑷€鏈夋晥锛夛�?
鎭㈠鍚庡叏缁裤�?
### �?33锛坄22876f2`锛夆€斺�?gate �?Debug 鎬ц兘棰勭�?
gate �?`-DCMAKE_BUILD_TYPE=Debug`锛坄-g` 鏃犱紭鍖栵級锛宍view_scale_benchmark_budget` 棰勭畻鎸?Release 瀹炴�?�?�?Debug �?7 涓舰鐘朵腑 3 涓秴棰勭畻锛堟渶鎱?256ms / 棰勭�?90ms锛涘悓鏈?Release 43.7ms锛夈�?**鎬ц兘棰勭畻涓嶈兘鍦ㄦ湭浼樺寲鏋勫缓涓婂垽�?*锛氱�?`#if defined(NDEBUG)` 鍥翠綇鍒ゅ畾锛涙湭浼樺寲鏋勫缓鎵撳嵃
`skipped: timing budgets require an optimized build (NDEBUG)`锛堣瘹瀹炶烦杩囷紝涓嶄吉瑁呴€氳繃锛夈�?
### 楠岃�?
| �?| 缁撴�?|
|---|---|
| **Linux gate** | `LINUX GATE PASS`锛沗CONFIGURE_EXIT=0 BUILD_EXIT=0 FAILED_COUNT=0 WINDOWS_H_COUNT=0 FACTORY_SYMBOL=present`锛沗67/67 tests passed` |
| Windows 鏋勫�?| exit 0锛涘叚绫昏瘖鏂�?0 |
| Windows ctest | **69/69, 0 failed**�?7.45s锛岀嫭鍗犺繍琛岋�?|
| 鍙樺�?| width 鍙栧€奸敊璇?�?�?:4099/:4491 |
| MUT- 娈嬬暀 | 0 |

### 鏁欒锛坉iscover �?44�?- **UNVERIFIED 蹇呴』瀹氭湡閲嶈瘯**锛氬畠琛ㄧず"鏈疆娌￠獙�?锛屼笉鏄?鏃犻渶楠岃瘉"�?- **"闈炴湰鎵瑰紩�?鍙奖鍝嶅綊鍥狅紝涓嶈眮鍏嶄慨澶?*锛氬畠闃诲楠岃瘉灏卞繀椤诲鐞嗐€?- **MSVC 鍏ㄧ�?�?GCC 鍏ㄧ�?*锛歚-Wmissing-field-initializers` / `-Wswitch` 鐨勯粯璁ら泦鍚堜笉鍚屻€?- 鐪嬪�?`FAILED_COUNT=N` 瑕佽�?N 涓洰鏍囩殑**鍏ㄩ�?* error锛屼笉鑳藉彧璇荤涓€鏉°�?- 鏈満 `ctest` �?WSL gate **骞惰璺?*浼氶€犳�?`desktop_gdi` 浼孩锛堣祫婧愮珵浜夛級锛屽繀椤荤嫭鍗犲璺戞牳瀹炪�?
### 鐘舵�?Linux �?`host_cli_*` / `desktop_gui` 绛夋鍓?UNVERIFIED 椤圭幇宸叉湁 gate 绾ц瘉鎹�?
鐪熸満椤癸紙U1/U2/U4鈥揢9銆乣--monitor N` 钀界偣锛変�?**UNVERIFIED**锛堥渶鐪熷疄澶氭樉绀哄櫒妗岄潰锛夈€?### �?34锛坄36430c1`锛夆€斺�?楠岃瘉宸ュ叿鑷韩鐨勪袱灞傜己闄?
**涓轰粈涔堢户�?*锛氭�?32/33 �?gate 閫氳繃浜嗭紝浣嗘垜鍦ㄥ�?`RTSC_TLS_OPENSSL` 浼犳挱鏃跺彂鐜版洿娣辩殑闂銆?
| �?| 闂�?| 璇佹�?| 淇�?|
|---|---|---|---|
| 1 | `scripts/linux-build-gate.sh` �?`core.autocrlf=true` 妫€鍑烘�?CRLF锛宐ash 鏃犳硶鎵ц�?| `file` �?`with CRLF line terminators`锛沗wsl bash gate` �?`line 29: $'\r': command not found`锛圗XIT=2�?| 鏂板�?`.gitattributes`锛坄*.sh text eol=lf`�? `git add --renormalize` |
| 2 | gate �?`RTSC_TLS_OPENSSL` 榛樿�?**OFF** 鏋勫�?�?OpenSSL 鍚庣浠庢湭缂栬瘧锛�? 鐢ㄤ�?`tls_server_regression_coalesced_first_record_no_stall` �?`#if` 瀹堝崼鎺?| Linux `server_security` **`Passed 0.01 sec`**�? tests/45 checks锛圵indows 7/60�?| gate 鏄惧�?`-DRTSC_TLS_OPENSSL=ON` |

**楠岃�?*
| 閰嶇�?| 缁撴�?|
|---|---|
| gate + `RTSC_TLS_OPENSSL=ON` | `LINUX GATE PASS`�?*68/68 tests passed**锛沗server_security` **8 tests/67 checks**锛汸0 鐢ㄤ�?`[ OK ]` |
| gate 榛樿锛圤FF�?| 鏋勫�?0 澶辫触锛沗server_security` 7/45 鍏ㄨ繃锛堝畧鍗槸璁捐鎬ч檷绾э紝**涓嶆槸鍒犳祴�?*�?|
| `.gitattributes` 鐢熸�?| 鍒犻櫎鍚?`git checkout` �?CR 瀛楄�?**0**锛宍file` 鎶ョ�?ASCII |
| Windows Release | 鏋勫�?exit 0銆佸叚绫昏瘖鏂�?0锛沗ctest -j1` **69/69, 0 failed**�?9.96s�?|

**缁撹�?*锛歀inux �?UNVERIFIED 鐘舵€佹鍓嶆槸**�?UNVERIFIED**鈥斺€斾笉鏄?鐜缂哄け"锛岃€屾�?
"楠岃瘉宸ュ叿鍧忕�?+ 璁よ瘉浜嗛敊璇厤缃?銆傜幇宸茬敤鐪熷疄璇佹嵁鏇夸唬銆?
**鏁欒锛坉iscover �?45�?*
- 楠岃瘉宸ュ叿鏈韩蹇呴』琚獙璇侊�?鏁呮剰鏀瑰潖 �?gate 鏄惁鐪熺殑澶辫�?婕旂粌锛夈€?- 鍙€夊悗绔粯�?OFF 鏃讹紝gate 蹇呴』鏄惧紡鎵撳紑锛屽惁鍒欐祴璇曡 `#if` 闈欓粯缂栬瘧鎺夈�?- `core.autocrlf=true` 鐨勪粨搴撳繀椤绘�?`.gitattributes` �?`*.sh` �?`eol=lf`�?- **0.01 �?閫氳�?鏄彲鐤戜俊�?*锛氬�?TLS 鎻℃墜鐨勫浠剁灛闂撮€氳繃锛屽簲鎬€鐤?娌¤窇"�?### �?35锛坄3bb033f`锛夆€斺�?gate 鍙俊閫€鍑虹爜 �?鎶撲笉浣?鐢ㄤ緥琚畧鍗帀"

**闂�?*锛氭�?34 淇�?gate 鐨勯厤缃紝�?gate 鐨勬柇瑷€浠嶅叏鏄仛鍚堢粨�?锛坄BUILD_EXIT`/`FAILED_COUNT`/`CTEST_EXIT`锛夈€傝�?`#if` 瀹堝崼鎺夌殑鐢ㄤ緥鍦?ctest �?鐓ф牱 `100% tests passed` �?**�?34 淇殑缂洪櫡锛屾�?34 �?gate 鎶撲笉浣?*�?
**淇�?*锛氫袱閬撹韩浠芥柇瑷�?
1. `ctest -N` 蹇呴』鍒楀�?`tls_openssl server_security desktop_input host_cli_periodic_stats_line`
2. 鐩存帴鎵ц�?`rtsc_server_security_tests`锛岃姹傚惈
   `OK ... tls_server_regression_coalesced_first_record_no_stall`

**鍙瘉浼€э紙绗?6鏉★細绾⑩啋绾⑩啋缁匡級**
| 鍙樺�?| 杈撳�?|
|---|---|
| M1 gate `ON`鈫抈OFF` | `LINUX GATE FAIL: required tests missing: tls_openssl` |
| M2 `:444 #if defined(RTSC_TLS_OPENSSL)`鈫抈#if 0` | `P0 ... did not execute` **�?* `REQUIRED_TESTS=present` �?�?閬撴柇瑷€鐙珛鏈夋�?|
| 鎭㈠�?| SHA256 `3AE7AFC7...9A8A` 涓€鑷达紱鍏ㄤ粨 `MUT-` 娈嬬暀 0 |
| 缁胯�?| `LINUX GATE PASS`�?8/68銆乣P0_REGRESSION=executed`銆乣FAILED_COUNT=0`銆乣WINDOWS_H_COUNT=0` |
| 璇�?| `bash -n` �?`SYNTAX_OK` |

**骞冲彴宸紓绮剧‘鍖?*锛坄ctest -N --show-only=json-v1` 瀵规瘮锛?- Linux 68 / Windows 69
- Windows-only: `desktop_gdi`, `tls`
- Linux-only: `tls_openssl`
- 鍏朵�?67 椤瑰畬鍏ㄥ悓�?�?宸紓鏄钩鍙板悗绔浛鎹�?*涓嶆槸鐢ㄤ緥涓㈠�?*

**鏁欒锛坉iscover �?46�?*锛氳仛鍚堟柇瑷€涓嶈鐩栬韩浠斤紱淇?楠岃瘉婕忔"鍚庡繀椤婚�?
"鎴戠�?gate 鐜板湪鑳芥姄浣忓畠鍚?锛涙柊澧炴柇瑷€蹇呴』鏋勯€?*鍙Е鍙戣鏂█**鐨勫彉寮傛潵璇佹槑鍏剁嫭绔嬫湁鏁堛€?### �?36锛坄d46b2c3`锛夆€斺�?鏂█閾剧鍒扮锛歷erify.ps1 蹇呴』鏍￠獙 gate 鐨勬柊鏂█

**闂�?*锛氭�?35 �?gate 鍔犱簡涓ら亾韬唤鏂█锛屼�?gate 鐨勫敮涓€娑堣垂�?`verify.ps1:448-464` 浠嶅彧鏍￠獙鍥涢」锛坄FAILED_COUNT`/`WINDOWS_H_COUNT`/`FACTORY_SYMBOL`锛夈�?**鏂█瀛樺�?�?鏂█琚秷�?* 鈥斺�?杩欐槸鎵?34/35 鏁欒锛坉iscover �?46锛夌殑鍚屽瀷澶嶅彂�?
**淇�?*锛歚verify.ps1:458` needle 鍒楄〃琛?`REQUIRED_TESTS=present`銆乣P0_REGRESSION=executed`�?娌跨敤鏃㈡湁 line-anchored 姝ｅ垯锛堜笉鏀惧涓哄瓙涓诧級�?
**鍙瘉浼€?*
| 鍙樺�?| 杈撳�?|
|---|---|
| gate 涓ゆ�?`echo` �?`true`锛坓ate �?EXIT=0�?| `verify.ps1` 鏂█鍧楋細`MISSING -> REQUIRED_TESTS=present`銆乣MISSING -> P0_REGRESSION=executed` |
| 鎭㈠�?| 鍏ㄤ�?`MUT-` 娈嬬暀 0 |
| 缂栫爜淇濈湡 | 棣栧瓧鑺?`35`锛堟�?BOM锛夈€乣CR=482` 鍧囨湭鍙橈紙瀛楄妭绾ф浛鎹級 |
| 璇�?| PowerShell 5.1 Parser `PARSE_OK` |

**鏁欒锛坉iscover �?47�?*
- 鏂█閾惧繀椤荤鍒扮锛氭瘡鍔犱竴鏉℃柇瑷€锛岀珛鍒诲湪**娑堣垂鏂?*琛ヤ竴鏉″搴旀牎楠屻€?- 鏀归潪 UTF-8/LF 鏂囦欢蹇呴』鐢ㄥ瓧鑺傜骇鏇挎崲锛沗ReadAllText`+`WriteAllText` 浼氬�?BOM 骞舵崲琛岀锛?  鍒堕€犱笌鍐呭鏃犲叧鐨勪吉 diff锛堟湰杞垜鐘繃涓€娆★紝宸插洖婊氶噸鍋氾級銆?### �?37锛坄44636b8`锛夆€斺�?涓ゅ璁?CONDITIONAL 鏀跺彛锛氬洓鏉?璺戜簡浠€涔堟棤浜烘柇瑷�?

**瀹¤缁撹�?*锛歑 �?Y 鐙珛鍧囧垽 CONDITIONAL锛岀己闄峰悓灞炰竴鏃忋€傚 `RTSC_TLS_OPENSSL` 浼犳挱閾惧弻鏂圭粨璁轰竴鑷翠笖涓庢垜涓€鑷达�?
**浼犳挱鎴愬姛锛涙�?32 鍏虫帀鐨勬槸涓€涓湁鏁堟祴璇曪紝�?34 鏄湡淇锛堟湁绾㈣瘉锛氭�?drain 鏀瑰潖 �?P0 鐢ㄤ緥绾級**�?
| # | 缂洪�?| 鏉ユ�?| 淇�?|
|---|---|---|---|
| D1 | gate �?`OK` 琛屽彲琚?鐢ㄤ緥浣?printf(`skipped:`)+return"鐭矾锛堟鏋朵粛鎵撳嵃 `[  OK  ]`锛夆�?闂ㄨ嚜鎴戣�?| X | OK �?+ �?`skipped:` + `tests>=8 / checks>=67` **涓嬮�?*锛堥噰绾?X锛歚server_tests` 655�?57 婕傜Щ锛岀瓑鍙峰彧鐢ㄤ簬绋冲畾濂椾欢锛?|
| D3 | gate �?Debug锛宍test_view.cpp` �?`#if defined(NDEBUG)` 棰勭畻鏂█**浠庢湭鎵ц�?* | Y/X | gate 杩藉�?`RelWithDebInfo` 鏋勫缓锛屽彧�?`rtsc_view_tests`锛岃姹?`VIEW_BUDGETS=executed` |
| �?| `test_gui_send.cpp` 鍏ㄥ�?`#if defined(_WIN32)`锛孡inux 娉ㄥ�?0 鐢ㄤ緥鍗?exit 0锛坄gui_send` 闀挎湡鍋囩豢锛夛紱**�?D1 鏃惰�?gate 鑷繁鎶撳嚭** | �?| `test_main.h` `ran_tests==0`鈫抈exit 2`锛沗gui_send add_test` �?`if(WIN32)`锛堢洰鏍囦繚鐣欑紪璇戯級 |
| P1 | `PartialGeometry` �?`mapped=false` 璇箟鏃犲畧鎶わ紱鏃㈡湁鐢ㄤ緥鍥犱俊浠讳綅鍦ㄦ渶鍓嶆案杩滄墦涓嶅�?mapped 鍒嗘�?| Y锛圶 绾犳褰掑洜�?| 涓や緥浠?`PhysicalGeometry(2,2)` 鍚勫潖涓€涓俊浠讳�?+ 鎸夐挳瀵圭収缁?|
| P2 | `CONFIGURE_EXIT` 琚�?34 閲嶅啓鏃跺垹�?| Y | 鎭㈠�?|

**鍙瘉浼€э紙姣忛」绾⑩啋缁匡�?*
| 鍙樺�?| 缁撴�?|
|---|---|
| P0 鐢ㄤ緥浣?�?`if(true){skipped;return;}` | `EXIT=1`锛宍suite self-skipped` |
| �?P0 浣撳�?1 �?CHECK | `EXIT=1`锛宍checks=66 want >=67` |
| `CHECK(best < budget*1e-7)` | `VIEW_RELEASE_EXIT=1`锛宍:1473` 涓夋�?FAIL |
| �?`!g.mapped` | `:751/:905/:914` �?|
| �?`!g.pixels_are_physical` | `:755/:908` �?|
| 鎷奸�?`RTSC_TEST_FILTER` | exit 2锛堜慨鍓?exit 0�?|

**楠岃�?*锛歀inux `LINUX GATE PASS` 67/67 + `VIEW_BUDGETS=executed`锛圧elease 7348 / Debug 7341 checks锛夛紱Windows 鏋勫缓鍏被璇婃柇鍏?0 + ctest **69/69**锛涘叏浠?`MUT-` 0�?
**鏈慨锛堢櫥璁帮紝涓嶅亣瑁呭鐞嗭級**锛歚kind="relative-move"` 鏃ュ織鏂囨湰闆跺畧鎶わ紙绾棩蹇楋紝鏂█鎴愭湰楂樹簬鏀剁泭锛夛紱Windows `-Wswitch` 闆跺畧鎶わ紱`rtsc_server_tests` checks 婕傜Щ锛沗real-server-test.ps1` 涓嶈�?ctest�?
**鏁欒锛坉iscover �?48�?*锛氭柇瑷�?鎵ц浜嗕粈涔?鑰岄�?鏄惁澶辫触"锛涢棬蹇呴』鑳借鎵撶孩锛堟瘡閬撴柇瑷€閰嶄竴涓彧瑙﹀彂瀹冪殑鍙樺紓浣擄級锛涗慨 A 绫荤己闄峰彲鑳芥毚闇?B 绫伙紙鏀?`test_main.h` �?`gui_send` 鐜板舰锛夛紱娉ㄩ噴閲岀�?涓よ€呴兘鍧忎細�?蹇呴』鐢ㄥ彉寮傚厬鐜般€?### �?38锛坄b9a633f`锛夆€斺�?�?D3 鐨勫悓褰㈡礊锛堝璁?X �?V8�?
**缂洪�?*锛氭�?37 �?D3 鍙柇瑷�?`VIEW_RELEASE_EXIT==0` �?鏃ュ織鏃?`skipped: timing budgets` 瀛楅潰閲?�?**check 鏁板彧鎵撳嵃涓嶆柇瑷�?*銆俋 �?V8 绾㈣瘉锛�?if defined(NDEBUG)`鈫抈#if 0` + 鏀?skip 鏂囨锛夛細
`VIEW_RELEASE_EXIT=0` / `7341 checks`锛圖ebug 鏁帮紝棰勭畻涓€鏉℃病璺戯級/ `VIEW_BUDGETS=executed` /
`LINUX GATE PASS` / `EXIT=0` 鈥斺�?**鍋囩�?*�?
**杩欐湰韬槸 D1 鐨勫悓褰㈠�?*锛氭垜鍒氬湪 D1 绔嬩�?鏂█浜у嚭閲忚€岄潪瀛楃涓茬己�?锛屽悓鎵圭殑 D3 灏辫繚鍙嶄簡�?
**淇�?*锛歚VIEW_MIN_CHECKS=7348`锛屾柇瑷�?`VIEW_CHECKS >= 7348`锛堜笅闄愶級�?宸�?7 = 涓冩�?bench CHECK�?*宸€兼�?閰嶇疆褰㈢姸"缈昏瘧鎴?鎵ц缁撴�?**�?
**鍙瘉浼€?*
| 鍙樺�?| 缁撴�?|
|---|---|
| V8 澶嶇�?| `EXIT=1`锛宍view budget bodies did not run (checks=7341, want >=7348)`锛屼�?`VIEW_RELEASE_EXIT=0`锛堜笉渚濊禆閫€鍑虹爜锛?|
| 鎭㈠�?| SHA256 `775301AB...8866`锛涘叏浠?`MUT-` 0锛沗7348 checks`锛沗LINUX GATE PASS` |
| 璇�?| `bash -n` �?`SYNTAX_OK` |

**X 瀵规�?37 鐨勫鏍?*�? 椤逛腑 D1 / Release delta / `gui_send` / `exit 2` 涓夋�?/ `CONFIGURE_EXIT` �?PASS�?鍞竴鏈繃鐨勬槸鏈壒淇�?V8銆俋 鍙︾籂姝ｏ細�?1 �?CHECK=66銆佸�?3 �?64锛屽潎绾紙鍙樺紓寮哄害宸紓锛岄潪鍒ゆ嵁宸紓锛夈�?
**鏁欒锛坉iscover �?49�?*�?鑳借�?�?宸叉柇瑷�?鈥斺€斿嚒琚墦鍗板嚭鏉ョ殑鏁板瓧锛岄棶"瀹冮敊浜嗚皝浼氬け璐?�?鏂板師鍒欏繀椤荤珛鍒诲洖鎵湰娆℃敼鍔紱鍙娴嬮噺鐨勫樊鍊兼瘮缁濆鍊兼洿鍙潬�?### �?39锛坄cc1591e`锛夆€斺�?涓ゅ璁?P1 鏀跺彛锛堥噸澶嶈�?/ 浜嬪疄閿欒 / 鏈畧鎶ゅ眰�?
涓ゅ璁″弻鍚戞敹鏁涘垽 **PASS**锛堟�?32/33/34/37/38锛夛紝闄勪袱鏉￠潪闃诲椤广€傛湰鎵瑰鐞嗐�?
| �?| 浜嬪�?| 澶勭�?|
|---|---|---|
| 鎴戠殑閲嶅瑕嗙�?| �?37 �?`:903-914` 涓庢棫鐢ㄤ緥 `:750-766`锛堣�?`150a6ea^`锛夐噸澶嶏紱鍒犳柊鍧楀�?`:751/:755` 浠嶇孩锛�?�?T0/T1�?| **鍒犻�?*锛屾棤瑕嗙洊鎹熷�?|
| 鎴戠殑娉ㄩ噴浜嬪疄閿欒 | `PartialGeometry(1920,1080)` �?span 鍚堟硶锛屽厛鎷掔殑鏄?`:80` trust �?`:82` �?capture锛涜�?span 鎷掔殑鏄?*璋冪敤鐐?*涓嶆槸杈呭姪鍑芥暟锛�?鎸囧嚭锛?| 鎸変簨瀹為噸鍐欙紝鏄惧紡鍖哄垎涓ゅ�?|
| 鐪熸鏃犱汉瀹堟姢鐨勫眰 | `PartialGeometry` 涓夌鍙樺紓鍏ㄧ豢锛?8/13922锛夆€斺€旀墦鐨勬槸璋冪敤鐐逛笅娓歌鍒?| 鏂板�?`desktop_input_partial_geometry_helper_contract` 鏂�?*杈呭姪鍑芥暟鑷韩杈撳嚭**锛涗笁鍙樺紓鐨嗙�?|
| Y �?P1-c | `main.cpp` 鍐呰�?switch 涓嶅彲鏂█锛孧SVC `-Wswitch` 涓嶄繚鎶わ紙�?`/w44062` C4062�?| 鎻愪�?`InputEventKindToken()` 鏀?`desktop_input_stats.cpp`锛泂witch 缁撴瀯鎬ф秷澶憋紱鏂板閫愬€兼灇涓剧敤渚嬶紱`kMouseRel�?mouse"` �?|

**鏈噰绾?*锛歒 �?`VIEW_MIN_CHECKS=7348` 鏄瓟鏁?銆傜悊鐢憋細7348 �?涓冩潯棰勭畻鎵ц�?鐨勫敮涓€鍙娴嬭瘉鎹紝浠庤繍琛岀粨鏋滄帹瀵煎嵆鑷瘉锛涘凡鐢ㄤ笅闄愭瘮杈?+ 娉ㄩ�?澧炲�?bench 椤婚噸鏂版爣�?�?
**楠岃�?*锛歐indows 鏋勫缓鍏被璇婃柇鍏?0 + ctest **69/69**锛汱inux `LINUX GATE PASS` 67/67 + `VIEW_BUDGETS=executed`(7348)锛沗rtsc_desktop_input_tests` **70 tests / 13934 checks**锛汬EAD blob 鍥涙枃浠剁函 LF�?
**鏁欒锛坉iscover �?50�?*�?鍙樺紓鍏ㄧ豢"�?瑙勫垯鏃犱汉�?鈥斺€斿繀椤诲厛鏋氫妇鍏ㄩ儴鎷掔粷璺緞鍐嶅垽鏂彉寮傛墦鍒板摢涓€閬擄紱"鏃犱汉瀹堟�?蹇呴』缁欏弽璇侊紙鍒犳棦鏈夌敤渚嬪悗鏄惁浠嶇孩锛夛紱娉ㄩ噴閲岀殑鍥犳灉閾炬槸涓嶅彲鎵ц鏂█锛屽啓"X 鎷掔粷浜?Y"鍓嶅繀椤婚€愯鏍稿鍒ゅ畾椤哄簭锛汳SVC 榛樿涓嶆姤婕忔灇涓撅紝瑕佸畧浣忔灇涓惧畬澶囨€у繀椤绘�?switch 鎻愭垚鍙崟娴嬬函鍑芥暟�?### �?41锛坄9e30a01`锛夆€斺�?`verify.ps1` 涓昏矾寰勪粠鏈€氳繃锛圖ebug 涓嬬殑鐩稿鍊嶇巼鏂█�?
**鍙戠�?*锛堟湰杞娆＄鍒扮璺?`verify.ps1 -LinuxBuild`锛夛細`ui` 娴嬭瘯鍦?Debug 涓嬬‘瀹氭€уけ璐ャ�?```
FAIL tests/test_ui.cpp:252  new_us <= 0.6 * ref_us
Debug ratio 0.77 / 0.79 / 0.77 (涓夋绋冲畾)   Release ratio 0.39 / 0.41
```
璇ユ柇瑷€鏄?*鐩稿鍊嶇巼**锛宍-Od` 涓嬫爣閲忓弬鑰冨惊鐜笌琚悜閲忓寲鐨勫揩璺緞涓€璧锋斁鎱€佹瘮鍊煎弽杞€?�?�?`f77b90f` 寮曞叆璧凤紝`verify.ps1` 鐨勯粯璁よ矾�?*姣忔閮界孩**�?
**涓轰粈涔堥暱鏈熸湭鍙戠幇**锛氭垜鎵€鏈?鍏ㄧ�?閮芥潵鑷?Release �?`build`锛沗verify.ps1` �?Debug �?`build\verify`�?**涓や釜鏋勫缓鐩綍锛屽彧鐩簡涓€涓?*銆備�?`-LinuxBuild` 杩炵画澶氳疆�?UNVERIFIED 鑰屾湭杩愯锛堜�?44 褰㈡€侊級銆?
| �?| 澶勭�?|
|---|---|
| `test_ui.cpp` | `#if defined(NDEBUG)` 鍥翠綇娴嬮噺 + 涓ゆ潯鏂█锛汥ebug 鎵撳�?`skipped: relative timing requires an optimized build (NDEBUG)` |
| gate | RelWithDebInfo 闃舵澧炲缓骞舵墽琛?`rtsc_ui_tests`锛屾柇瑷�?`UI_RELEASE_EXIT=0` + �?skip 鏂囨�?+ `checks >= 86`�?*涓嶉噸鐘壒 33 �?鏀规垚 skip 灏卞畬浜?** |
| `verify.ps1` | needle �?`UI_RATIO=executed`�?24/137 鎷嗕袱绉嶆帾杈烇紙閲囩撼瀹¤ X�?|
| 娉ㄩ�?| 淇鎵?39 閭ｆ鑷浉鐭涚浘鐨勬敞閲婏紙姹傚€奸『搴?+ `:81/:82` �?PG 杈撳嚭涓嶈捣鍐冲畾浣滅敤�?|
| 鏂囨�?| `docs/spec/input-injection-seam.md` �?`InputEventKindToken` 澹版槑锛堟壒 39 婕忥�?|

**`UI_MIN_CHECKS=86` 鏉ョ�?*锛歀inux 20 tests/86 checks锛沇indows 50/265锛圵in32-only 鐢ㄤ緥宸锛夈€?瀹炴�?Linux Debug 84 / Release 86锛屽�?2 = 涓ゆ潯璁℃椂鏂█銆?
**鍙瘉浼€?*
| 鍙樺�?| 缁撴�?|
|---|---|
| `RgbaToBgra` 姣忔杩唬�?64 �?volatile 鑷�?| Release ratio 11.31锛宍:253`/`:254` 鍙岀�?|
| `#if defined(NDEBUG)`鈫抈#if 0` + 鏀?skip 鏂囨�?| `UI_RELEASE_EXIT=0` �?`ui ratio body did not run (checks=84, want >=86)` |

**楠岃�?*锛歐indows Release 鍏被璇婃柇�?0 + ctest **69/69**锛沇indows Debug ctest **69/69**锛堜慨鍓?68/69锛夛紱Linux `LINUX GATE PASS` 67/67 + `VIEW_BUDGETS=executed`(7348) + `UI_RATIO=executed`(86)�?
**鏁欒锛坉iscover �?51�?*�?鍏ㄧ�?蹇呴』鎸囨槑鏋勫缓绫诲瀷涓庣洰褰曪紱榛樿閰嶇疆鎵嶆槸涓昏矾寰勶紱UNVERIFIED 浼氱疮绉垚鐩插尯锛涗慨涓€绫荤己闄峰繀椤诲叏浠撴壂鎻忓悓鍨嬶紙鏈�?7 澶勮鏃舵柇瑷€涓�?2 澶勬槸鐩稿鍊嶇巼锛夈€?### �?42锛坄1b38b8c`锛夆€斺�?checks 涓嬮檺鍙琛ヨ冻锛堝�?X锛夛細鏀圭敤浣撳唴閮ㄦ爣璁拌�?

**缂洪�?*锛堝悓鏃忕涓夋澶嶅彂锛夛細鎵?41 �?`UI_MIN_CHECKS=86` / `VIEW_MIN_CHECKS=7348` �?浜у嚭閲忎笅闄?�?�?checks 缁熻鐨勬槸"鎵ц浜嗗灏戞 CHECK" �?**浠讳綍鏃犲叧鎭掔�?CHECK 閮借兘琛ヨ�?*�?
| 鏀诲嚮锛堢�?gate 绔埌绔級 | 鏃т唬鐮佺粨鏋?|
|---|---|
| ratio �?`#if 0` + 鏀规枃�?+ �?2 涓亽鐪?CHECK | `86 checks` / `UI_RATIO=executed` / `LINUX GATE PASS` |
| bench �?`#if 0` + �?7 涓亽鐪?CHECK | `7348` / `7348 >= 7348` / gate PASSES |

**闈炲鎶椾篃浼氭墦寮�?*锛歑 �?GROW 瀹為獙鈥斺€旀甯哥粰 `test_ui.cpp` �?2 �?CHECK 鍚庡熀绾垮�?88�?姝ゅ�?body 澶辨晥姝ｅソ钀藉湪 86 涓嬮檺涓婏紙GROW=2 �?PASSES锛夈€傛祴璇曡嚜鐒跺闀夸細鑷繁鎵撳紑杩欎釜娲炪€?
**淇�?*锛氭柇瑷�?*鍙湁璇ヤ綋鎵嶄骇鐢?*鐨勫壇浣滅敤锛堜綋鍐呴儴 `printf` 杈撳嚭琛岋級
- view锛歚grep -c "\[bench\]" >= 7`
- ui锛歚grep -q "rgba->bgra 1280x1024:"`
- checks 涓嬮�?*闄嶇�?*�?濂椾欢瑙勬ā寮傚父"鐨勮緟鍔╂鏌ワ紝涓嶅啀鎵挎媴涓捐瘉璐ｄ�?

**鍙瘉浼€?*
| 鏀诲嚮 | 缁撴�?|
|---|---|
| view `#if 0`+�? CHECK+鏀规枃�?| `EXIT=1`锛宍bench lines=0, want 7` |
| ui `#if 0`+鏀规枃�?�? CHECK | `EXIT=1`锛宍measurement line missing` |
| ui `#if 0`+鏀规枃�?�? CHECK锛圙ROW�?| 鍚屼�?`EXIT=1` |
| 鏈敼浠ｇ爜 | `VIEW_BUDGETS=executed` / `UI_RATIO=executed` / `LINUX GATE PASS` |

**椤哄甫淇敞閲婄�?4 �?*锛堜�?53锛夛細`:80` �?`!mapped || !pixels_are_physical`锛圤R锛夛�?
浠讳竴鍗婄炕杞粛琚嫆銆佷袱鍗婂叏 true 鎵嶉€氳繃锛涗笖 `PartialGeometry` 鍗充娇涓ゅ崐�?true 浠嶈�?`:82`
�?capture 鎷掞紙`InjectRect` 榛樿�?width/height=0锛夛�?*姘歌繙涓嶄細 mapping**�?锛坴1 �?span 鍏堟�?銆乿2 鑷浉鐭涚浘銆乿3 �?OR �?AND 涓旈敊璇翠細 mapping銆傦�?

**楠岃�?*锛歀inux `LINUX GATE PASS` 67/67 + `VIEW_BUDGETS=executed`(7348) + `UI_RATIO=executed`(86)�?Windows Release 鍏被璇婃柇�?0 + **69/69**(74.33s)锛沇indows Debug **69/69**(75.82s)锛涘叏浠?`MUT-` 0�?
**缁撹鏇存**锛氭帴鍙楀璁?X 瀵规�?38 鐨勬洿姝ｏ紙PASS �?PASS-with-caveat锛屽綋鏃舵湭�?�?CHECK"璺緞锛夈€?鏈�?view/ui 涓€骞舵敹鍙ｏ紝�?33/35/38/41/42 杩欎竴鏃忥紙"鐢ㄥ彲琚ˉ瓒崇殑鑱氬悎閲忎妇璇佹墽琛?锛夌粨鏉熴€?
**鏁欒锛坉iscover �?52/53�?*锛氬垽鏂?鏌愭浠ｇ爜鎵ц浜嗗�?鐨勫敮涓€鍙潬璇佹嵁鏄娈典唬鐮?*鑷繁浜х敓鐨勫壇浣滅�?*�?鍐欐敞閲婂墠蹇呴』閫愯鏍稿鍒ゅ畾椤哄簭銆�?&`/`||` 鏂瑰悜涓庨粯璁ゅ€硷紝鏀逛笁娆′粛閿欏氨鏀逛负鍏堝仛瀹為獙銆?### �?43锛坄f8c24e8`锛夆€斺�?鐢ㄤ�?52 鐨勫師鍒欏洖澶存壂锛�? 鏂█涔熸湁"�?CHECK"�?
�?42 淇�?view/ui 鍚庯紝鎶婁緥 52 鐨勫垽鎹紙**"杩欎釜璇佹嵁锛岄櫎浜嗘垜瑕佽瘉鏄庣殑閭ｆ浠ｇ爜锛岃繕鏈夎皝鑳戒骇鐢燂紵"**�?褰撲�?*妫€鏌ラ�?*鍥炲ご鎵?gate 鐨勫叾浣欐柇瑷€锛屽綋鍦哄彂鐜版�?35 �?P0 鏈夊畬鍏ㄧ浉鍚岀殑娲炪€?
| �?| 鍐呭�?|
|---|---|
| 缂洪�?| gate 鏂�?`tests>=8 && checks>=67`锛涙�?`CHECK(got_challenge)` 鎹㈡垚涓や釜 `CHECK(true)`锛宑hecks 67�?8锛堜粛鈮?7锛夆�?`EXIT=0` / `P0_REGRESSION=executed` / `LINUX GATE PASS`锛宒rain 鍥炲綊鏂█娑堝�?|
| 淇�?| P0 鎴愬姛璺緞鎵撳�?`  drain: challenge surfaced after coalesced record`锛堝叏浠撳敮涓€锛夛紱gate 鏂█璇ヨ |
| 绾㈣�?| 鍚屼竴鏀诲嚮 �?`EXIT=1`锛宍drain marker missing`锛屼笖鍙樺紓�?checks=68 **浠嶉珮浜?67** �?鎶撲綇瀹冪殑鏄爣璁拌�?|
| 缁胯�?| 鏈敼浠ｇ爜 �?`P0_REGRESSION=executed`�? tests/**67** checks锛孭ASS |

**gate 鏂█鍒嗙被鑷煡锛堟鍚庡繀椤荤淮鎸侊級**
- **韬唤绫?*锛堜笉鍙鍒浜х敓锛夛細`REQUIRED_TESTS`(ctest -N 鍚嶅�? / `FACTORY_SYMBOL`(nm 绗﹀�? /
  `P0_REGRESSION`(浣撳唴鏍囪�? / `VIEW_BUDGETS`([bench] 琛屾�? / `UI_RATIO`(娴嬮噺琛?
- **闆跺€肩�?*锛堜笉鑳藉亣锛夛細`FAILED_COUNT=0` / `WINDOWS_H_COUNT=0` / �?`*_EXIT=0`
- **涓嬮檺绫?*锛堜粎杈呭姪锛屼笉鍐嶆壙鎷呬妇璇侊級锛歚SEC/VIEW/UI_MIN_CHECKS`
�?宸叉棤浠讳綍鏂█渚濊禆"鎬绘暟杈惧埌涓嬮�?鏉ヨ瘉鏄庢煇娈典唬鐮佹墽琛岃繃銆?
**鏈疆鑷韩澶辫�?*锛氭彁浜や俊鎭�?淇�?8 tests/68 checks"锛屽疄娴嬩粛�?**67**锛堟柊澧?printf 涓嶄骇鐢?CHECK锛夈�?鍑帹鐞嗗啓鏁板�?= 鏈獙璇佹柇瑷€锛屽凡鏇存�?
**楠岃�?*锛歀inux `LINUX GATE PASS` 67/67 + `P0_REGRESSION=executed` + `VIEW_BUDGETS=executed`(7348) + `UI_RATIO=executed`(86)锛沇indows Release 鍏被鍏?0 + **69/69**(73.93s)锛涘叏浠?`MUT-` 0�?
**鏁欒锛坉iscover �?54�?*锛氭柊鍘熷垯纭珛鍚庡繀椤荤珛鍒诲洖鎵棦鏈夊叏閮ㄥ悓绫绘柇瑷€�?鍔犱簡涓ら亾鏂�?�?涓ら亾閮藉彲�?锛堝彲鑳戒緷璧栧悓涓€涓彲鏃佽矾閲忥紝搴旀寜璇佹嵁鏉ユ簮鍒嗙粍鑰岄潪鎸夋潯鏁帮級锛?*淇敼鍚庡繀椤婚噸鏂版祴閲忔暟瀛楋紝鍑帹鐞嗗啓鐨勬暟瀛楀悓鏍锋槸鏈獙璇佹柇瑷€**�?### �?44锛坄a9f69ca`锛夆€斺�?鏇存鎵?43 鐨勮鐩栧０鏄庯細鏍囪琛岃瘉鏄庤矾寰勶紝涓嶈瘉鏄庢柇瑷€瀛樺�?

瀹¤ X 鐢ㄧ�?gate 鎺ㄧ炕鎴戜袱澶勭粨璁猴紝鎴戠嫭绔嬪鐜扮‘璁?*浠栧叏�?*�?
| 鎴戠殑閿欒 | 瀹炴�?|
|---|---|
| �?43 澹扮О"鏀诲嚮 B锛坄CHECK` �?涓や�?`CHECK(true)`锛夆�?EXIT=1, drain marker missing" | **EXIT=0 / LINUX GATE PASS**銆傛垜褰撴椂�?printf �?CHECK **涓€璧峰垹浜?*锛岄偅鎵嶆槸 marker 娑堝け鐨勫師�?|
| 鏂█鍒嗙被�?`P0_REGRESSION` 褰掑�?韬唤绫伙紙涓嶅彲琛ヨ冻�? | 鏀诲嚮 C锛堝彧鍒?`CHECK(got_challenge)`銆佷繚鐣?printf锛夆�?**EXIT=0**銆傚畠鏄?*璺緞绫?* |

**鏍瑰洜锛堝師鐞嗘€э級**锛歚CHECK` 瀹忓彧璋?`report_failure`�?*涓嶄腑姝€佷笉鏀规帶鍒舵�?*锛坄tests/test_framework.h:47-53`锛夈�?浠讳�?浜у嚭鐗╂柇瑷�?锛堟棩蹇楄 / 鏂囦�?/ 璁℃暟锛夊彧鑳借瘉�?*杩欐璺緞琚蛋鍒?*锛屼笉鑳借瘉�?*鏌愭潯鏂█璇彞杩樺湪**�?X 楠岃瘉浜嗕簰鏂ユ垚鍔?澶辫触鍙屾爣璁拌璁★紝鍚屾牱鍏充笉�?鍒犳柇瑷�?�?
**澶勭�?*锛氫笉鍔犳柊鏈哄埗锛堜笉瀛樺湪鑳芥�?鍒犳柇瑷�?鐨勬満鍒讹級锛岃€屾槸**鎶婅竟鐣屽啓杩涗唬鐮?*
- `scripts/linux-build-gate.sh`锛氭柊澧?COVERAGE BOUNDARY �?- `tests/test_server_security.cpp`锛氬啓鏄?What it proves / What it does NOT prove

**gate 鏂█涓夋。鍒嗙被锛堟洿姝ｅ悗�?*
| �?| 鏂�?| 鑳藉�?|
|---|---|---|
| 韬唤绫?| `REQUIRED_TESTS`(ctest -N 鍚嶅�? / `FACTORY_SYMBOL`(nm 绗﹀�? | 涓嶅彲琚ˉ瓒?|
| **璺緞绫?* | `P0_REGRESSION` / `VIEW_BUDGETS` / `UI_RATIO` | 璇佹�?璧板埌浜?锛屼笉璇佹槑"鏂█杩樺湪" |
| 璁℃暟绫?| `SEC/VIEW/UI_MIN_CHECKS` | 浠呰緟鍔?|

**棰濆鎺㈡煡锛堟湭鏀逛唬鐮侊紝鐧昏涓烘湭楠岃瘉�?*锛氫负纭 P0 鏄惁瀹堟�?drain 瀹炵幇锛屽
`tls_schannel.cpp` / `tls_openssl.cpp` / `security_layer.cpp` �?4 �?drain 浣嶇疆鍋氬彉寮傦�?
**P0 鍧囨湭鍙樼孩**锛坄M7`銆乣max_out>=1`銆佷袱澶?`buffered_input` 寰幆銆乣pending_cipher_` �?Receive锛夈�?鏈€鍚庝竴绉嶈鍏跺畠鐢ㄤ緥鎶撳埌锛? failing锛夛紝浣?P0 涓嶆槸瀹堝崼鑰呫€?�?**P0 �?drain 璇箟瀹堟姢寮哄害 UNVERIFIED锛屼笉瀹ｇО瀹冨畧浣忎簡 drain�?*

**楠岃�?*锛歀inux `LINUX GATE PASS` + 涓夋爣璁板潎 executed锛沇indows Release 鍏被鍏?0 + **69/69**(81.79s)锛涘叏浠?`MUT-` 0�?
**鏁欒锛坉iscover �?55�?*锛氬彉寮傚繀椤诲敮涓€涓?*鍏堣窇鍚庡啓**鈥斺€旀垜杩欐鍏堝啓缁撹鍚庤窇鍙樺紓锛岀粨鏋滀袱鑰呬笉瀵瑰簲锛?"淇鐢熸晥"鐨勮瘉鎹繀椤荤敱鑴氭湰鍘熷杈撳嚭浜х敓锛涗骇鍑虹墿鏂█鐨勮鐩栦笂闄愭槸"璺�?鑰岄�?鏂█瀛樺�?�?### �?45锛坄261582c`锛夆€斺�?鏇存�?P0 瀹堟姢鐐癸細�?`server_security_layer.cpp:194`锛屼笉鏄鎴风�?mirror

**鎴戞�?44 �?3 鑺傞敊浜?*�? 涓彉寮傚叏閮ㄦ墦閿欐枃浠讹紝鍥犳"P0 娌″畧�?drain"鏄敊璇粨璁恒�?瀹¤ X 鎸囧嚭骞跺鐜帮紝鎴戠嫭绔嬬‘璁ゃ€?
| 鎴戞敼鐨?| 瀹為檯鏄粈�?| 涓轰綍鏃犳晥 |
|---|---|---|
| `tls_schannel.cpp` M7 | Windows 鍚庣�?| Linux gate 涓嶇紪璇?|
| `tls_openssl.cpp` �?`max_out` 鍒嗘�?| 鍚庣閫氱敤 | 鏈敤渚?`max_out=0`锛岃蛋涓嶅埌 |
| `security_layer.cpp:244/:321` | **瀹㈡埛绔?mirror** | 娉ㄩ噴鑷堪 "The server half is the critical path; this client mirror�? |
| 鍚屾枃浠?`pending_cipher_` �?Receive | 鍚屼�?| 鍚屼�?|

P0 �?`ServerSecurityLayer`锛宒rain �?`src/security/server_security_layer.cpp:194`�?`tests/test_server_security.cpp:35` 娉ㄩ�?*鏈韩灏卞啓鐫€** "which lives in ServerSecurityLayer::DriveCredssp"�?
**鏇存鍚庣殑缁撹�?*
- 鏀?`:194` �?P0 **�?*锛坄test_server_security.cpp:611 got_challenge`�?*鍞竴澶辫触鐢ㄤ�?*�?  �?P0 �?`:194` 鐨勫敮涓€瀹堝崼锛?*�?34 缁撹鎴愮珛锛孶NVERIFIED �?VERIFIED**
- 鏀?`:292`锛坄ReceivePdu` 鏁版嵁闈?drain锛夆�?鏁存�?ctest **67/67 鍏ㄧ�?*
  �?**鏂扮櫥璁帮紙涓�?*锛歚:292` 鏃犱换浣曠敤渚嬪畧鎶?
**澶勭�?*
- `server_security_layer.cpp:292` �?COVERAGE 娉ㄨ锛堟棤瑕嗙�?/ 鍏虫帀鍏ㄧ�?/ `:194` 鍦ㄥ彟涓€闃舵涓嶈兘鏇夸唬 / 瑙﹁揪鏉′欢�?- `test_server_security.cpp:600-603` �?瀹堟姢鐐规槸 `:194`锛屾湰鐢ㄤ緥鏄畠鍞竴瀹堝�?
- gate COVERAGE BOUNDARY 鍚屾锛沗LIB_BYTES` 鏍囨�?`output only, not asserted`

**鏈疆鑷韩澶辫�?*锛歚WriteAllLines` 鏀?gate �?*�?*�?CRLF 瀵艰�?`bash -n` 澶辫触锛堜緥 47 澶嶅彂锛屽凡璁拌繃涓€娆★級�?
**楠岃�?*锛歀inux `LINUX GATE PASS` 67/67 + 涓夋爣璁?+ `FAILED_COUNT=0`锛沇indows Release 鍏被璇婃柇�?0 + **69/69**(87.04s)锛沗bash -n` SYNTAX_OK锛涘叏浠?`MUT-` 0�?
**鏁欒锛坉iscover �?56�?*锛氬彉寮傚繀椤诲厛浠庢祴璇曢噷鐨勭被�?grep �?*琚祴瀵硅薄鐨勫疄鐜版枃浠?*鍐嶄笅鎵嬶紱
"鍙樺紓鍏ㄧ豢"闄や�?鏃犱汉瀹堟�?杩樻�?鎵撻敊浣嶇疆"杩欎竴瑙ｉ噴锛涢暅鍍?瀵圭О瀹炵幇鏄渶鍗遍櫓鐨勮浼ょ偣銆?### �?46锛坄8739643`锛夆€斺�?�?`:292` 鏁版嵁闈?drain 琛ョ敤渚嬶紙閲囩撼瀹¤ X �?59+8 琛屾柟妗堬級

**鎴戞�?45 鐨勫垽鏂敊�?*锛氭垜鍐?`:292` "no current test constructs"锛屽彧鐣欒竟鐣屾敞閲娿€?瀹¤ X 鍙嶅骞?*鑷繁鍐欏嚭鐢ㄤ緥璺戦€氱孩鈫掔�?*銆傛垜閲囩撼�?
**鎴戠殑鎺ㄧ悊缂洪�?*锛氬彧鎼滀�?`ReceivePdu`锛堟祴璇曢噷鏃犺皟鐢級灏辨柇�?鏃犳硶鏋勯€?�?**鍒拌揪璇ュ惊鐜殑閰嶆柟灏卞湪鍚屼竴娴嬭瘯鏂囦欢�?*鈥斺€擿server_security_layer_hybrid_without_ex_omits_euar`
锛坄:231-291`锛夌�?`ScriptedTls` + 3 �?`Step()` + 5 �?CredSSP �?`Want::kDone`�?鍞竴缂虹殑�?`ScriptedTls::buffered_input()` 纭紪鐮?`return 0`�?
**瀹炵�?*
- `tests/test_tls_scripted.h`�?24 琛岋級锛歚buffered_input()` 杩斿�?`buffered_`锛堥粯璁?0锛夛�?
  `stage_for_test(bytes)`锛沗Receive(nullptr,0)` 鍚愬嚭鏆傚瓨骞舵竻闆?- `tests/test_server_security.cpp`�?72 琛岋級锛歚server_security_layer_data_plane_drain_lifts_coalesced_record`
  鈥斺�?椹卞姩鍒?`kDone` �?stage 涓€鏉″畬�?TPKT �?`ReceivePdu(nullptr,0)` �?瑕佹�?1 �?frame 涓斿唴瀹圭浉鍚?
**鍙瘉浼€э紙Linux RelWithDebInfo 鐪熻窇锛?*
| 鐘舵�?| 缁撴�?|
|---|---|
| 姝ｅ�?| 9 tests / 79 checks, 0 failing |
| `:292` �?`while(false)` | **9 tests / 78 checks, 1 failing**锛宍:361 frames.size()==1u (got 0, want 1)`�?*鍞竴澶辫触�?* |
| 鎭㈠�?| 鍏ㄧ豢锛宍MUT-` 0 |

**椤哄�?*锛歚:292` 娉ㄩ噴鐢?"no test exercises this branch" 鏀逛负 "Guarded by <鐢ㄤ緥鍚?"
锛堟秷闄や細杩囨湡鐨勬柇瑷€涓庢偓绌?plan.md 鎵瑰彿寮曠敤锛夛紱gate �?COVERAGE BOUNDARY 淇濈暀锛堟弿杩?P0 marker 鐨勮兘鍔涜竟鐣岋級銆?
**楠岃�?*锛歀inux `LINUX GATE PASS` 67/67 + 涓夋爣璁?+ `FAILED_COUNT=0`�?Windows Release 鍏被璇婃柇�?0 + 鐩存帴璺?8/72锛堝惈鏂扮敤渚嬶�? ctest **69/69**(85.94s)锛涘叏浠?`MUT-` 0�?
**鏁欒锛坉iscover �?57�?*�?娌℃湁鐜版垚鐢ㄦ�? �?"鏃犳硶鏋勯€?鈥斺€斿甯冧笉鍙祴鍓嶅繀椤婚�?
"杩涘叆璇ョ姸鎬佺殑鏈€鐭矾寰勬槸浠€涔堛€佸摢涓凡鏈夋祴璇曞埌杈句簡鐩搁偦鐘舵€?�?杈圭晫娉ㄩ噴鏄細杩囨湡鐨勬柇瑷€锛?*鍙獙璇佺殑灏变笉璇ュ彧鍐欒竟鐣?*锛圵5 �?鍐欐�?浠呴€傜敤浜庡師鐞嗕笂涓嶅彲楠岃瘉鐨勬儏褰級銆?### �?47锛坄abd1f3e`锛夆€斺�?C9 鍚屽瀷鎺掓煡锛氬鎴风 3 �?drain 鍏ㄩ儴鏃犲畧�?
�?6 �?`:292` 鏃舵垜鍙湅浜嗚蹇嗛噷鐨勫悓鍨嬬偣銆俙git grep -n buffered_input` 鐪熸壂鍏ㄤ粨
�? 瀹炵�?+ 5 璋冪敤鐐癸級鍙戠�?`src/security/security_layer.cpp` 杩樻�?3 �?drain�?`:244`锛圖riveCredssp锛夈€乣:321`锛圖riveEuar锛夈€乣:409`锛圧eceivePdu锛夈�?**閫愪�?`while(false)` 鍚庢暣妫?ctest 67/67 鍏ㄧ�?鈥斺�?涓夊閮芥棤瀹堟姢銆?*

鏂板�?3 涓敤渚嬶紙tests/test_security_layer.cpp�?120 琛岋級锛屽鐢ㄥ凡鏈夐厤�?+
`ScriptedTls*` 瑁告寚閽?+ `stage_for_test`銆傜孩璇侊細

| 鍙樺�?| 缁撴�?|
|---|---|
| `:244` �?`while(false)` | 22/162�?*1 failing**锛沗:368 r.want == kWrite` |
| `:321` �?`while(false)` | **1 failing**锛沗:406 r.want == kDone` + `:407` |
| `:409` �?`while(false)` | **1 failing**锛沗:449 frames.size() == 1` |
| 鎭㈠�?| 22/162�?*0 failing**锛沗MUT-` 0 |

涓夊娉ㄩ噴鏀逛负 "Guarded by <鐢ㄤ緥鍚?"锛涘�?:242 "The server half is the critical path;
this client mirror keeps the two symmetric." 宸蹭笉鎴愮珛锛屼竴骞舵浛鎹�?
楠岃瘉锛歀inux gate `LINUX GATE PASS` 67/67 + 浜旀爣璁?+ `FAILED_COUNT=0`�?Windows Release 鍏被璇婃柇�?0 + ctest **69/69**�?8.95s锛夛紱`bash -n` SYNTAX_OK锛沗MUT-` 0�?
鏁欒锛坉iscover �?58锛夛細WriteAllLines 鎭掔敤鐜鎹㈣锛堜笌鎵╁睍鍚嶆棤鍏筹紝渚?47 鐨勬牴鍥狅級�?鎸夎鍙锋敼鏂囦欢鍓嶅繀椤绘牳瀵圭洰鏍囪鍐呭锛岃兘鎸夋枃鏈敋鐐规浛鎹㈠氨涓嶈鎸夌储寮曪紝鏀瑰畬蹇呴�?`git diff` 閫愯纭�?### �?48锛坄7bfb413`锛夆€斺�?�?`TlsByteTransport::Read` 姝诲惊鐜?
`src/net/gateway_transport.cpp:555` �?`if (tls_->buffered_input() > 0) continue;` �?`for(;;)` 閲岋細鍚庣�?*涓嶅畬鏁?* TLS 璁板綍鏃?`Receive(nullptr,0)` 杩斿�?`kNeedMoreInput`
涓斾笉娑堣€楋紝`buffered_input()` 姘歌�?> 0 �?姝诲惊鐜€?
**绾㈣�?*锛歚ScriptedPartialRecordTls` + 鏂扮敤渚嬶紝淇鍓?`receive_calls == 1 (got 101)`�?`n == kReadTimeout (got -1)`锛涗慨澶嶅悗 120/1210 鍏ㄧ豢銆?
**淇�?*锛歚buffered_before` 鍓嶅悗瀵规瘮锛屽彧鏈夌紦鍐?*鍑忓�?*�?`continue`锛涘惁鍒欒惤�?`raw_->Read`�?
**C9 澶嶆�?*锛氬叏浠?5 �?`buffered_input()` 寰幆锛屼粎姝や竴澶勭己閫冮€革紱鍏朵綑鍥涘閮芥槸
`while` + `if (status == kNeedMoreInput) break;`�?
楠岃瘉锛歀inux gate `LINUX GATE PASS` 67/67 + 浜旀爣璁帮紱Windows 鍏被璇婃柇�?0 + ctest **69/69**(74.55s)�?`MUT-` 0銆傞娆?gate �?view bench 鍋跺彂绾紙0.89 vs 0.60锛夛紝鍚屼簩杩涘埗杩炶窇 5 �?0.11-0.12 鍏ㄧ豢锛?鍒ゅ畾鐜鍣０锛坉iscover �?60锛夛紝鏈皟 budget�?### �?49锛坄5300160`锛夆€斺�?淇鍙峰紩鐢ㄦ紓绉?+ 鏇存渚?8 缂栭€犲嚭澶?
瀹¤ X 澶嶆牳鎵?6/47 �?PASS锛屾�?2 鏉℃枃妗ｇ己闄凤紝鎴戣嚜楠屼袱鏉￠兘鎴愮珛銆?
**缂洪�?1锛堜腑锛?*锛氭�?7 鎻掓敞閲婂鑷磋鍙蜂笅绉伙紝娉ㄩ噴閲岀�?3 澶勫紩鐢ㄦ病鍚屾�?
锛坄test_security_layer.cpp:373` �?`:323`銆乣:411` �?`:413`�?`test_server_security.cpp:294` �?`:300`锛夈�?*淇硶锛? 澶勫叏鏀圭鍙峰紩鐢?*
锛坄SecurityLayer::DriveEuar` 绛夛級锛宍git grep` 琛屽彿寮曠敤�?0�?
**缂洪�?2锛堜綆浣嗘€ц川涓ラ噸�?*锛氫�?8 鎴戝�?�?7 璁扮殑鏄敼 .sh 绂佹�?WriteAllLines"鈥斺�?**缂栭€犲嚭澶?*銆備�?7锛坄:724`锛夊疄闄呰 `ReadAllText`+`WriteAllText` �?BOM銆丆RLF鈫扡F�?鏂瑰悜鐩稿弽銆傚凡鐢ㄥ疄娴嬫浛鎹細`ReadAllText`+`WriteAllText(UTF8 no BOM)` 蹇犲疄淇濈暀琛屽熬锛?`WriteAllLines` 鎭掔敤鐜鎹㈣涓旈潪骞傜瓑锛堟瘡�?+1 灏鹃儴鎹㈣锛夈�?鍞竴瑙勫垯锛氬彧鐢?ReadAllText鈫扲eplace鈫扺riteAllText锛岀鐢?WriteAllLines锛屽啓瀹屽繀�?CR/LF�?
閲囩�?X 绗笁鏉★細澶氬鎸夌储寮曟彃鍏ュ繀椤讳粠鍚庡線鍓嶃�?
楠岃瘉锛�? 鍏被璇婃柇�?0锛汱inux ctest 67/67锛沇indows ctest 69/69�?3.79s锛夛�?
Linux gate `LINUX GATE PASS` + `FAILED_COUNT=0`锛沗MUT-` 0�?### �?50锛坄2d07aee`锛夆€斺�?�?`orders_apply.h` 鐨勮繃鏈熸柇瑷€

`include/rtsc/render/orders_apply.h:50` �?"BS_HATCHED and BS_PATTERN are not implemented yet
(TODO 3b3)"锛屽疄闄?`src/render/orders_apply.cpp:337-342` 鏃╁凡鍒嗗彂銆備笌渚?7 鍚屾棌锛氫細杩囨湡鐨勬柇瑷€�?
鍙樺紓璇佹槑鏂版敞閲婁负鐪燂細`BS_PATTERN` �?`false &&` = 5 failing/224 failed checks�?`BS_HATCHED` �?`false &&` = 5 failing/1870 failed checks锛涙仮澶?103/5793 鍏ㄧ豢銆?
C9 鍚屽瀷澶嶆煡锛歚capabilities.cpp:722`銆乣orders_apply.cpp:347`銆乣gateway_transport.h:299` 鍧囧噯纭紱
`cliprdr_client.h:94`/`file_list.h:5` �?feature-gap锛圲NVERIFIED锛夈�?
楠岃瘉锛�? 鍏被璇婃柇�?0锛汱inux 閲嶅�?0 閿欒�?+ 103/5793锛沇indows ctest **69/69**�?8.35s锛夛紱`MUT-` 0�?### �?52锛坄5349d77`锛夆€斺�?kClosed 鏄庢枃涓㈠け + 闄堟棫鏋勫缓瀹堝�?

**B锛堝璁?X 鎶ワ紝浣?涓�?*锛歚gateway_transport.cpp` 涓ゅ�?`&& status != kClosed`
�?鏄庢枃闈炵┖ + 鍚屾椂鎶ュ叧�?鐨勬暟鎹涪寮冦€備袱鍚庣鍧囧彲杈撅紙OpenSSL `:390-398`�?SChannel `:654-658`锛夈€傛柊澧?`ScriptedClosingTls` + 2 鐢ㄤ緥锛岀孩鈫掔豢锛屽悇鑷彉寮傚敮涓€瀹堟姢銆?drain 鍒嗘敮鍔?hardened EOF�?
**C**锛歚orders_apply.h` �?kUnsupported 璇存槑琛ヤ笂"宸插鐞嗕絾鍙傛暟瓒婄晫"�?
**椤哄�?*锛歚Write` 鏈熼棿鏄庢枃鍏ラ槦锛坄pending_.insert`锛夋鍓嶉浂瑕嗙洊锛屾柊�?`ScriptedReadDuringWriteTls` + 鐢ㄤ緥锛屽彉寮傞獙璇併€?
**鏇存�?*锛歚:655` �?`e.status` 鏄垜鑷繁鐨勫彉寮傛畫鐣欙紝HEAD 鏃犳缂洪櫡�?
**verify.ps1 闄堟棫鏋勫缓瀹堝�?*锛氭�?1 �?dry-run 鍒ゆ嵁鎶撲笉�?mtime 鍥為€€�?鏀逛负鍐呭�?size+mtime 鎸囩汗锛屼笉涓€鑷村嵆鍒犵洰褰曢噸寤恒€傜孩璇侊細mtime 鍥為€€ 30 澶╄Е鍙戦噸寤恒€?
楠岃瘉锛�? �?0锛沢ateway 124/1234锛汱inux ctest 67/67锛沇indows ctest 69/69�?`verify.ps1` �?`-LinuxBuild` �?EXIT=0锛堝悗鑰?LINUX GATE PASS锛夈�?### �?53锛坄9389bd8`锛夆€斺�?verify.ps1 鎸囩汗鏀瑰唴瀹瑰搱甯?+ M3/M5 瑕嗙�?

**4 涓寚绾规礊锛堝璁?X 鏀诲嚮锛屽疄娴嬬‘璁わ級**锛欰 `assume-unchanged`銆丅 鏈窡韪枃浠躲�?C `showUntrackedFiles=no` 涓夌閮借兘璁╂棫鎸囩汗"涓嶅�?锛汥 git 澶辫触鏃?fp 閫€鍖栦�?`SHA256("")`锛坒ail-open锛夈�?**淇�?*锛氭敼涓?`Get-ChildItem -Recurse -File -Force` + 閫愭枃浠?SHA-256锛屼笉渚濊禆 git锛涙灇涓句负绌哄�?`exit 1`�?椤哄甫瑙ｅ喅"鏀?docs 灏卞叏閲忛噸�?鐨勬垚鏈棶棰橈紙瀹炴祴涓嶅啀瑙﹀彂锛夈€?
**M3**锛歨ardened EOF锛坄:565`锛夐浂瑕嗙洊 �?琛ヤ簩娆?Read 鏂█锛岀孩璇?`:3931`/`:3932`�?**M5**锛歚ScriptedReadDuringWriteTls` �?`close_with_data`锛屾柊澧?kClosed-during-Write 鐢ㄤ緥锛?绾㈣�?`:4007`銆傛敞锛�?�?`&& e.status` 鍙樺紓鏄瓑浠峰彉寮傦紙e �?kOk锛夛紝涓嶅彲鏉€涔熶笉璇存槑娴嬭瘯寮便€?
**娉ㄩ噴鏇存**锛歚ScriptedClosingTls` �?"real backend answers kNeedMoreInput" 鍙�?SChannel 鎴愮珛銆?
楠岃瘉锛�? �?0锛沢ateway 125/1243锛汱inux 67/67锛沇indows 69/69锛汱inux gate PASS锛沗MUT-` 0�?### �?54锛坄40d2d47`锛夆€斺�?鎸囩汗琛?reparse point fail-closed

瀹¤ X 澶嶆牳鎵?3 �?PASS锛屾畫鐣?1 娲烇細`Get-ChildItem -Recurse -File` 闈欓粯璺宠繃鎺ュ悎鐐?鐩綍绗﹀彿閾炬帴
锛堟垜鑷繁澶嶇幇锛氭帴鍚堢偣涓嬬殑 `value.h` 瀹屽叏涓嶅湪缁撴灉閲屼笖涓嶆姤閿欙級銆傞�?mtime 鍥炲�?�?Ninja 涔熶笉閲嶇紪
�?"鏍戝彉浜嗕絾 verify 鎶ョ�?�?
淇硶锛氶亶鍘嗗墠鎵?reparse锛屾湁鍒?`exit 1`銆傜孩璇侊紙鎶藉�?verify.ps1 鐪熷疄浠ｇ爜鍧楋級锛氬共鍑€�?exit=0�?鍔犳帴鍚堢偣 �?`fingerprint refuses to run: 1 reparse point(s) ... cannot be hashed` exit=1�?褰撳墠鍥涙爲 reparse=0锛屼袱涓?verify 鍏ュ彛鍧?EXIT=0�?
琛ㄨ堪鏇存锛歯2 鏂�?`:3934/:3935`銆乄rite-kClosed `:4010`�?MUT- 0" 绮剧‘涓?鏋勫缓杈撳叆 0"�?### �?55锛坄5993d24`锛夆€斺�?鍙嫆缁濈洰褰曞�?reparse + 鏄惧�?-ErrorAction Stop

瀹¤ X 澶嶆牳鎵?4 PASS锛屾姤涓ゆ潯鍔犲浐椤癸紝瀹炴祴鍧囨垚绔嬨�?
**鍔犲�?1**锛氫袱澶?`Get-ChildItem` �?`-ErrorAction Stop`锛屾潈闄愭嫆缁濈殑瀛愭爲鍙潬鍏ㄥ�?EAP 鍏滃簳銆?瀹炴祴鏃犺鍙傛�?+ EAP=Continue + deny 鏃讹紝fp �?鏂囦欢涓嶅瓨�?**閫愬瓧鑺傜浉�?*锛堥潤榛樿烦杩囷級銆傚凡琛ャ�?
**鍔犲�?2**锛氭�?4 鎷掔粷鎵€鏈?reparse锛屼�?OneDrive 鏈按鍚堟枃浠朵篃鏄?reparse锛堝疄娴?392/400锛夛�?
浼氭案涔?exit 1銆傚疄娴嬪彂�?*鏂囦欢鍨?reparse 浼氳�?`-Recurse -File` 鏋氫�?*锛堝彲鍝堝笇锛夛�?
鍙湁鐩綍鍨嬫槸鐩插尯銆傛敼涓哄彧鎷掔�?`PSIsContainer -and ReparsePoint`�?
绾㈣瘉锛堟娊鍙栫湡瀹炰唬鐮佸潡锛夛細骞插噣 exit=0锛涙枃浠堕摼鎺ヤ笉鎷掔粷涓旂洰鏍囧彉鍖栬鎶擄紱鐩綍鎺ュ悎�?exit=1锛涙仮澶?fp 鍘熷€笺�?楠岃瘉锛歚verify.ps1` �?`-LinuxBuild` �?EXIT=0锛堝悗鑰?LINUX GATE PASS锛夛紱鏋勫缓杈撳�?MUT- 0�?### �?56锛坄d4f341a`锛夆€斺�?view bench 鎸夋祴閲忛噸�?
涓変釜鏁帮細绌洪�?0.11-0.16ms / 鍣０宄板€?0.89ms锛堝苟琛屾瀯寤猴紝7.4x�? 鐪熷疄鍥炲綊 1.47-1.53ms�?2-14x锛夈�?姣忕敤渚嬫柊�?`iters` 浣挎牱鏈?�?0ms锛堟姽骞冲皬鐢ㄤ�?7.4x vs 澶х敤�?2.1x 鐨勮礋杞芥晱鎰熷害宸紓锛夛�?
棰勭畻鏀逛负�?4x 绌洪棽鍊硷紱鏈夌晫鍗曟閲嶈瘯銆?Rule 16锛氶€愬儚绱?闄ゆ�?�?11 鐢ㄤ緥绾紱float 娣峰�?�?1:1 22ms�? 鐢ㄤ緥绾紱鎭㈠鍏ㄧ豢�?
### �?57锛坄f68eeb9`锛夆€斺�?flood witness 纭畾鎬у�?

X 鎶ヨ礋杞戒笅 flaky锛屾�?14 娆″叏缁挎湭澶嶇幇锛屼絾浠ｇ爜缁撴瀯鍒嗘瀽鍑虹湡鍥狅細launcher �?accept 寰幆閲屽悓�?璋冪敤锛坄server.cpp:2491`锛夛紝鏃у疄鐜拌祵娴嬭瘯绾跨▼�?40ms 鍐呭弽搴斻€傛敼涓哄叆鍙ｈ鏁拌瘑鍒渶鍚庝竴涓?launcher +
鏈夌晫绛夊緟 `stop_began`�?Rule 16锛氳烦杩囨墍�?`session->Stop()` �?`RED_TIMEOUT live=8` + `FAIL stop_cleared`锛屼笉鍙橀噺浠?load-bearing�?
### 鐜锛堜緥 70�?WSL �?`/mnt/f/tctp` 浜ゅ弶缂栬瘧鍗犳弧锛坙oad 8.7�? sqlservr/beam.smp锛岃В閲婁笁娆?bench 鍋跺彂绾€?
楠岃瘉锛�? �?0锛泂erver 55/641锛泇iew 60/7348锛汱inux 67/67锛沇indows 69/69锛汱inux gate PASS锛汳UT- 0�?
### �?58锛坄9beeab0`锛夆€斺�?flood 娴嬭瘯鐨勬敞鍐岀瓑寰呴绠楅�?launcher 鏆傚仠缂╂斁

�?鍒嗘敮瀹屽�?閫愪釜璺?`RTSC_TEST_LAUNCH_DELAY_MS`锛屽彂鐜?**`delay_ms=200` 鏃舵祴璇曡嚜宸辩�?*
锛坄launches=6 registered=-1`�? failed checks锛夛紝`{0,1,5,40}` 鍏ㄧ豢銆?鏍瑰洜锛歭auncher �?accept 寰幆閲屽悓姝ユ墽琛?�?`delay_ms �?(kConnect-1)` 涓茶鍖栨敞鍐岋�?
鑰岀敤渚嬬殑娉ㄥ唽绛夊緟鍥哄�?1 s銆傚け鏁堥槇鍊肩�?140 ms�?淇硶锛歚register_budget_ms = min(2000 + 4 �?delay_ms �?kConnect, 60000)`�?楠岃瘉锛歞elay �?{0,1,5,40,200,1000} �?2 �?= 12/12 缁匡紝`started_after_stop=1` 鎭掑畾銆?Rule 16锛氱缉鏀鹃�?�?鍥哄�?1000 �?**鍙�?delay=200 �?*锛屽叾浣欏叏缁裤�?C0锛氬叚绫昏瘖鏂�?0锛汱inux 67/67�?4.84s锛夛紱Windows 69/69�?4.37s锛夛紱Linux gate PASS锛汳UT- 0�?### �?59锛坄ca0aad1`锛夆€斺�?淇�?6 寮曞叆鐨?gate 鏂█閫€鍖?
bench 閲嶈瘯琛屽師�?`[bench]` 鏍囪锛岃 gate �?`grep -c "\[bench\]" >= 7` 璁′负缁撴灉琛?�?涓€涓敤渚嬭缂栬瘧鎺?+ 鍙︿竴涓噸�?= 7 �?鍋囩豢锛堜笌�?2/�?2 鍚屾棌锛屾垜鑷繁杩濆弽锛夈�?淇硶锛氶噸璇曡鏀?`[bench-retry]` + 閫愮敤渚嬭韩浠芥柇瑷€锛堟爣绛惧悗蹇呴』绱ц窡鏁板瓧涓诧級銆?绾㈣瘉锛�?鍦烘櫙锛? 缁撴�?+ 1 retry锛変慨鍓?exit=0銆佷慨鍚?exit=1锛汥 鍦烘櫙锛堟崲鐢ㄤ緥锛変粎韬唤鏂█鑳芥姄銆?Rule 16锛氭敼鍥?`[bench]` �?B 鍋囩豢澶嶇幇锛涘垹韬唤寰�?�?D 鍙樼豢銆?楠岃瘉锛歀inux gate PASS 67/67锛涚湡�?RelWithDebInfo `bench_lines=7 retry_lines=0`锛沇indows 69/69锛汳UT- 0�?### �?60锛坄bb6d371`锛夆€斺�?bench 娉ㄩ噴浜嬪疄閿欒�?+ iters 淇�?

娉ㄩ噴绉?棰勭畻绾?4x 绌洪�?瀹為�?3.3x�?0.9x锛涚О"1.5-2x 浣欓�?瀹炴�?1.43x锛涚О"鏍锋湰鈮?0ms"�?2x/1.33x 涓嶆垚绔嬨€?鎸夊疄娴嬮噸鍐欐敞閲?+ iters 2x 2�?�?.33x 4�?�?Rule 16锛歮emcpy鈫掗€愬儚绱?鍙栨ā �?1:1 9.22/1.20 绾€乴etterbox 9.59/1.10 绾�? failing/2 failed�?楠岃瘉锛歊elWithDebInfo 7 缁撴灉琛?0 閲嶈�?60/7348锛汱inux gate PASS锛沇indows 69/69锛汳UT- 0�?### �?61锛坄7c54e1a`锛夆€斺�?閲囩�?X锛歠lood 闃插尽鎬ф�?+ 鐪熷�?deadline + bench 娉ㄩ噴鍘婚€愬€?
1. **flood 鍒ゆ�?*锛歚index == kConnect` 鍋囪�?launcher 璋冪敤搴?== 娉ㄥ唽搴忥紝�?   `server.cpp:2509` 鍥炴粴娉ㄥ唽鏃惰娆¤皟鐢ㄥ凡璁″叆 �?鏀逛负 `session_count() >= kConnect`
   + `gate_claimed` CAS锛屾柊澧?`gate_waited`/`gate_expired` 骞舵柇瑷€銆?2. **deadline**锛氬疄娴?`sleep_for(1ms)` = 15.50ms�?000 �?�?78s锛堥�?5s锛夆�?鏀?`steady_clock` 10s�?3. **bench 娉ㄩ�?*锛歑 瀹炴�?13.3x鈥︺€佹垜瀹炴�?10.9x鈥︼紝姣斿€奸殢鏈哄櫒婕傜Щ杩?2x �?鍒犻€愬€艰〃锛屾敼杩颁笉鍙橀噺銆?Rule 16锛氬�?`gate_waited.store` �?6 鍊煎叏绾紱`>= kConnect`鈫抈+1` �?鍏ㄧ孩涓?witness 褰掗浂銆?楠岃瘉锛歡ate PASS锛沇indows Release 69/69锛沇indows Debug verify.ps1 69/69锛涜礋杞?NEW 0/6锛汳UT- 0�?鏈鐜板０鏄庯細X �?OLD 1-2/6 绾紝鎴戝悓鏉′欢 0/8�?### �?62锛坄8a35947`锛夆€斺�?gate �?璁℃�?鍗囩骇涓?韬�?+ 瀹為檯宸ヤ綔�?

閲囩�?Y2 �?E5/搂D3/搂E �?X �?Q3 �?5 鏉★�?
1. bench �?`[bench-calls] calls=N want=M` + gate 鏂�?`calls>=want`锛圷2 �?`return 0.01;` 鏀诲嚮 �?7 failed�?2. `VIEW_BENCH_LINES -lt 7` �?`-ne 7`锛堢�?8 鐢ㄤ緥寮哄埗鏀?gate�?3. `nm --defined-only`锛圲 绗﹀彿鍋囬槼锛岀湡�?archive 澶嶇幇锛?4. `SEC_TESTS -ne 9` + checks>=79
5. `gate_claimed`/`gate_entered`/`gate_parked` 涓夌偣鏂█锛圶 鐨勫亣缁挎敾�?�?鍏ㄧ孩锛?鍙嶉┏锛�? �?1:1 棰勭畻鏀跺埌 4x"浼氫綆浜?0.89ms 鍣０宄板€硷紝涓嶉噰绾筹紝鏀逛负闄愬�?�?x 缁撴瀯鍥炲綊"�?椤哄甫闂悎�?0 涓ゅ�?UNVERIFIED锛圖ropFileList 宸插疄鐜帮紝鍙樺紓绾㈠湪 test_drop_files.cpp:419锛夈�?楠岃瘉锛歡ate PASS锛汻elWithDebInfo 60/7355锛沇indows Release 69/69锛汥ebug verify.ps1 69/69锛汳UT- 0�?### �?63锛坄4d50ae2`锛夆€斺�?marker 闄愬�?case 鍖哄�?+ 澶х敤渚嬮绠楁寜璐熻浇閲嶆爣�?
1. P0/UI marker 鏀?case 鍖哄潡闄愬畾锛堢湡瀹炰簩杩涘埗绾㈣瘉锛氬€熺敤 marker �?suite 9/79 鍏ㄧ豢銆佹棫 PASS銆佹�?FAIL�?2. 鎴戠涓€鐗?awk 姝ｅ垯澶氫竴绌烘�?�?鍏ㄥ舰鐘?NO MATCH锛坔onest 鏃ュ織琚嫆锛夛紝`bash -n` 鏃犳硶鍙戠幇
3. `awk -v case=` �?gawk 鍐呯疆鍚?�?fatal 涓嶅伐浣滐紝鏀瑰悕 `want`
4. C/D 绌虹櫧杈圭晫锛堝熬闅忕┖�?CRLF锛夆�?鎸夌敤渚嬪悕 + 鍓ョ┖鐧?5. `:180` OK 琛岄敋�?`^\[  OK  \] <case>$`
6. 棰勭畻鎸夎礋杞藉疄娴嬮噸鏍囧畾锛?x 30 / 0.8x 150 / 0.5x4K 115 / 1.33x 18 / 0.4x4K 280
   �? 杞礋杞界豢闆堕噸璇曘€佹渶鍧忎綑閲?61%�?7. 璇氬疄鐧昏�?.4x 4K 鍊嶇�?2.5 �?generic 璺緞锛屼笁绉嶅彉寮備粎 1.02-1.05x �?璇ョ敤渚?ms 棰勭�?
   鏃犳硶琛ㄨ揪 2x 绠楁硶鍥炲綊锛屽彧鑳芥姄 �?x锛涘凡鍦ㄦ敞閲婂啓鏄庯紝绮剧粏瀹堟姢浜ょ粰 0.5x 4K�?楠岃瘉锛歡ate PASS锛汱inux 67/67锛沇indows Release 69/69锛汥ebug verify.ps1 69/69锛汳UT- 0�?### �?64锛坄8711c9a`锛夆€斺�?[bench-calls] 瑙ｆ瀽鍣ㄧ暩褰㈣�?fail-closed

閲囩�?Y2 �?锛歚sed` 涓嶅尮閰嶈鍘熸牱杈撳嚭浼氳浠ユ暟瀛楀紑澶存爣绛剧殑鐣稿舰琛岄潤榛橀€氳繃銆?鏀逛负 `NF != 2 || 闈炵函鏁板瓧 || calls<want` 涓夎€呬换涓€鍗?fail銆備簲鍦烘櫙 5/5 绗﹀悎銆?鏈疆涓夋楠岃瘉鑴氭湰鑷韩澶辫锛堢墖娈典笉瀹屾�?寮曞彿浜屾瑙ｆ�?if 璇箟鍐欏弽锛夆�?discover �?82�?楠岃瘉锛歡ate PASS 67/67 + 涓夋爣璁帮紱MUT- 0�?### �?65锛坄0f4fcfa`锛夆€斺�?鏇存鍒嗘敮瀹堟姢褰掑睘 + gate 鎻愬彇鍣ㄨ嚜妫€

1. **X 绾犳鎴?*�?.5x 4K �?uniform 蹇矾寰勶紙13.92�?4.89锛夛�?.8x �?generic�?0.50�?9.18
   鍒ゅ埆鍔涙渶寮猴級锛?.4x 4K 鏄潪鏁存暟鍊嶇巼鐨勫瓨娲绘€у畧鎶ゃ€傛�?3 娉ㄩ噴褰掑睘鍐欏弽锛屽凡鏀广€?2. **gate 鎻愬彇鍣ㄨ嚜妫€**锛堥噰绾?X 寤鸿锛夛細`selftest_p0_block_has_marker()` 鐢ㄥ唴鑱斿仴搴锋棩蹇?   鍏堣窇锛涢噸鏂版敞鍏?澶氫竴绌烘牸姝ｅ�?�?`-v case=` 涓や釜鍘嗗彶閿欒锛岃嚜妫€�?REJECTED�?3. **X �?G 鍦烘�?*锛歑 瀹炴�?rejected锛堟纭級锛屾垜涓婃姤琛ㄥ�?accepted 鈥斺�?鎴戠殑琛ㄩ敊浜嗭紝G 涓嶆敼銆?楠岃瘉锛歡ate PASS 67/67锛汻elWithDebInfo 60/7355锛沇indows Release 69/69锛汥ebug verify.ps1 69/69锛汳UT- 0�?### �?66锛坄53fde63`锛夆€斺�?marker 鎻愬彇鍣ㄥ洓杈圭晫闂悎 + 鍙屽悜鑷

1. **Y2 鐪熺己闄?*锛氬潡鍦ㄧ洰鏍囩敤渚?OK/FAIL 鍚庝笉闂悎锛坄inb` 浠嶄�?1锛夛紝marker-after-OK /
   marker-after-FAIL 鍧囪璇帴鍙椼€備慨娉?`tag=="RUN" && name==want`锛屼慨鍚?5/5 姝ｇ‘銆?2. **X fail-OPEN**锛欻EAD 鑷鍙拤鎺ュ彈鏂瑰悜锛宍return 0` �?marker 闂ㄥ凡姝昏€?gate �?PASS�?   鏀瑰叡�?helper `selftest_marker_extractor` 閽夊洓杈圭晫锛涘叚涓彉�?P0+UI 鍏ㄩ�?caught�?3. **Y2 UI_CASE 鏈帴绾?*锛歚-v want` 纭紪鐮?�?鏀?`${UI_CASE}`�?4. **鏁板瓧鍙帹瀵煎�?*锛氭晱鎰熷害 = budget/base�?.5x-12.1x锛夛紝鍐欐槑 2x 缁撴瀯鎬у洖褰掍笉鍙銆?楠岃瘉锛歀inux gate PASS 67/67锛沇in Release 69/69锛沇in Debug 69/69锛汳UT- 0�?### �?67锛坄7a6d268`锛夆€斺�?eval 娉ㄥ叆闈?+ 澶у皬�?tag + 鎾囧彿鎾曞紩�?
1. **X 1.1**锛歚eval` 娉ㄥ叆瀹炴祴鍙揪 �?鏀?`printf -v` + `${!logvar:-}`锛屾敞鍏ラ潰娑堝け銆?2. **X 1.2/1.4**锛歨elper 鏀跺熬 `unset -f`锛沗mktemp` 澶辫触缁欏噯纭姤閿欍€?3. **Y2 澶у皬�?tag**锛歚[ ok ]` 涓嶉棴鍚堝潡 �?鏀瑰ぇ灏忓啓鐧藉悕鍗曪�?/4 姝ｇ‘銆?4. **Y2 鑷垜绾犳**锛歚^\[[^]]*\]` 浼氭�?`[rtsc-server]`/`[GCC]` 褰撹竟鐣?�?鍋囩孩锛屾敞閲婄姝€?5. **鎴戣嚜宸辩殑鏂伴敊璇?*锛歛wk 鍗曞紩鍙风▼搴忓唴鎾囧彿鎾曞紑寮曞彿锛宍bash -n` 鍏ㄦ枃浠朵粛 rc=0
   锛堝紩鍙锋€婚噺骞宠　锛夛紝鎻愬彇鍣ㄥ彉姘歌繙 accept銆傛娴嬮潬鐗囨绾?`bash -n` + 鍦烘櫙鐭╅樀�?6. **鑷鎵╁埌鍏竟鐣?*�?灏忓啓鍏抽棴�?reject�?鍧楀唴鏂规嫭鍙疯椤?accept�?楠岃瘉锛歀inux gate PASS 67/67锛沇in Release 69/69锛沇in Debug 69/69锛汳UT- 0�?### �?68锛坄546edab`锛夆€斺�?涓冭竟鐣岃嚜妫€ + RUN 澶у皬鍐欏榻?+ 鍒犳瀹堝�?

1. **Y2 鍥涗釜瀹芥�?fail-open**锛圡ARKER_LOOSE/PREFIX銆丯AME_PREFIX/PREFIX2锛夊叏閮ㄥ鐜板苟淇細
   �?鎴�?marker 蹇呴�?reject"锛坄${marker%??????}` 鍘诲熬閮級�?鍓嶇紑鐢ㄤ緥鍚嶅繀�?reject"�?2. **Y2 �?RUN 澶у皬�?*锛氭�?`tolower(tag)=="run"` 鏃犳晥锛涚湡姝ｆ牴鍥犳槸鍚嶅瓧鍓ョ姝ｅ�?
   `[A-Z]+` 鍙悆澶у�?�?鏀?`[A-Za-z]+`�?/8 鎷煎�?accept�?3. **鍒犻櫎鎴戞壒67 鐨勬瀹堝�?*锛氭拠鍙烽潤鎬佸畧鍗嚜韬甫鎾囧彿浠庢湭鐢熸晥锛涜涔夐椄鏄竷杈圭晫鑷銆?4. **鏂板彂鐜?fail-OPEN**锛歚logvar=rc` �?`return "$rc"` �?0锛堟案涔呮崯鍧忕殑鎻愬彇鍣ㄤ篃閫氳繃锛夈�?   鍔犲悎娉曞悕鏍￠�?+ 灞€閮ㄥ悕榛戝悕�?+ readonly 妫€�?+ printf -v 鍑嗙‘鎶ラ敊�?楠岃瘉锛歀inux gate PASS 67/67锛沇in Release 69/69锛沇in Debug 69/69锛汳UT- 0�?### 锟斤�?69锟斤拷`18ac6d3`锟斤拷锟斤拷锟斤�?十锟侥边斤拷锟皆硷拷 + 锟斤拷锟斤拷/锟斤�?marker 锟斤拷锟斤拷

1. **Y2 锟斤拷锟斤拷**锟斤拷MARKER_TAIL / MARKER_MID 锟斤拷锟斤拷漏锟斤拷锟竭边斤拷全 ACCEPT锟斤拷锟斤拷锟窖硷拷 head 锟截断革拷锟角ｏ�?
   MARKER_CASE_INS锟斤拷`[Dd]rain`锟斤拷锟斤拷锟斤�?marker 锟斤拷锟斤拷锟斤拷锟叫讹拷为"拼写锟斤拷锟斤拷"锟斤拷锟斤拷 fail-open锟斤拷锟角记★拷
2. **tail 锟截断改憋拷锟斤�?* `${marker:0:${#marker}*2/3}`锟斤拷锟教讹�?6 锟街凤拷锟斤�?len==6 时锟斤拷锟缴空达拷锟斤拷锟斤�?
3. **X 锟斤拷锟斤拷锟斤�?*锟斤拷实锟斤�?vacuous pass 锟斤拷锟斤拷 false green锟斤拷锟斤拷锟斤拷取锟斤拷锟斤拷 rc=1锟斤拷锟斤拷
   锟斤拷锟斤拷同锟饺憋拷准锟杰撅拷 `*a*|*A*`锟斤拷锟斤拷锟斤�?declare 锟斤拷锟绞碉拷狻?4. **marker 锟斤拷锟斤拷锟斤拷锟斤拷** `<=12` 直锟斤拷 return 1锟斤�?
锟斤拷证锟斤拷Linux gate PASS 67/67锟斤拷Win Release 69/69锟斤拷Win Debug 69/69锟斤拷MUT- 0锟斤�?
### �?70锛坄672b684`锛夆€斺�?鏇存鏁扮粍娉ㄩ�?+ 鏁存暟鍙橀噺鎷掔粷 + 鎺㈤拡鐙珛�?
1. **X 鏇存鎴戠殑鏁扮粍鏈哄埗瑙ｉ�?*锛歚printf -v V` �?`[0]`銆乣$V` �?`[0]`锛岃鍐欏悓鍧€�?   鏁版嵁璺緞瀹屽ソ锛堝疄�?`wc -l < "${V}"` = 3锛夈€傛垜鎵?9 �?"vacuous pass" 鏄敊鐨勶紝
   娉ㄩ噴宸查噸鍐欍€備粛鎷掔粷鏁扮粍锛岀悊鐢辨敼�?鏁版嵁璺緞鏄惧紡鍙"�?2. **`declare -i`** 鍘熷�?fail-closed 浣嗘姤閿欒瀵硷紱鍔犳樉�?`*i*` 鍒嗘敮锛屽洓绉嶇粍鍚堝疄�?rc=1�?3. **鎺㈤拡鐙珛�?*锛圶 �?Q3锛夛細瀹炴�?`ONLY_FAIL_CLOSE_BROKEN` �?P04 缁胯�?P03 绾�?
   `CLASS_REGEX_[Dd]` �?P10b 缁胯�?P09 �?�?涓ょ粍鎺㈤拡涓嶇瓑浠凤紝鍏ㄤ繚鐣欍€?   鏇存�?X 涓€澶勶細P10锛堜氦鏇垮ぇ灏忓啓锛変篃鎶撲笉鍒?`[Dd]`锛岀櫥璁颁负宸茬煡鐩插尯锛堥�?fail-open锛夈�?4. **2/3 缁存�?*锛圶锛氭�?1/2 鏄悓杞寸Щ鍔ㄤ笉澧炵淮搴︼級�?5. **鎴戣嚜宸辩殑澶辫�?*锛歚rule16_b68.py` 鐨勫彉寮傛浛鎹覆闅忔簮鐮佹紨杩涜€屽け鏁堬紝杈撳嚭 "MISSED"
   瀹炰�?鍙樺紓鏈簲�?锛涙�?`rule16_final.py` �?11/11 caught銆傝鍏?discover �?95�?楠岃瘉锛歀inux gate PASS 67/67锛沇in Release 69/69锛沇in Debug 69/69锛汳UT- 0�?
### �?71锛坄f354a1c`锛夆€斺�?鏇存澶у皬鍐欐帰閽堟敞閲?+ 鎷掔�?nameref

1. **X �?Q1**锛氶敊璇?A锛堥瀛楁瘝澶у啓锛�?鑷繁鎾ゅ洖 鈥斺�?gate �?awk 1 鍩烘瀯閫狅紝
   瀹為檯浜у�?`DrAiN: cHaLl...`锛岄瀛楁瘝纭负澶у啓銆傞敊璇?B�?浜ゆ浛鑳芥姄 [Dd]"锛夋垚绔嬶紝
   宸查噸鍐欎负 KNOWN GAP 娈点�?2. **X �?nameref**锛歚declare -n` flag 涓插彧鏈?`-n`�?*瀹屽叏缁曡繃鏁扮粍瀹堝�?*
   锛坣ameref鈫掓暟缁勬椂鍐欑�?`REAL[0]`锛夈€傚凡鍔?`*n*` 鍒嗘敮銆?3. **X �?flag 椤哄�?*锛歚*i*` 鏀?`*a*` 涔嬪悗姝ｇ‘锛�?ai` �?鏁扮�?鏇村噯纭級锛屼笉璋冩暣�?4. **14 褰㈢姸鐭╅樀**锛歱lain/export = 姝ｅ父锛涘叾�?12 绉嶅叏閮ㄦ嫆缁濄�?5. **X �?�?**锛歚extract_fn` helper 閲囩撼涓烘柟娉曞瑙勫垯锛堝啓鍏?memory锛夛紝涓嶅姞�?gate�?楠岃瘉锛歀inux gate PASS 67/67锛沇in Release 69/69锛沇in Debug 69/69锛汳UT- 0�?
### �?72锛坄90d54b6`锛夆€斺�?閿氱偣璇存硶鏇存�?+ 灏忓�?RUN 鍥炲綊鎺㈤拡 + 鏈缃彉閲忔嫆缁?
1. **X 鐨勭粓�?*锛氭垜娉ㄩ噴"閿氱偣鑳介棴�?[Dd] 缂哄�?閿欎簡銆傜湡瀹炲嚱鏁颁綋鍥涜薄闄愬疄娴嬶�?
   閿氱�?[Dd] 浠嶆帴鍙?`Drain`锛屼笖鏂板亣绾袱鏉★紙inline-ref / trailing-text锛夈�?   娉ㄩ噴宸查噸鍐欎�?閿氱偣涓嶉棴鍚堝�?+ 鍞竴鐪熶慨娉曟槸琛ユ帰�?+ 绫诲彉浣撴棤�?�?2. **Y2 鐨勬柊鍙戠幇**锛歚[A-Z]+` 鍥為€€鑳借 11 鎺㈤拡鍏ㄧ豢锛堝皬鍐?RUN 鏃犳帰閽堬級�?   宸插�?`[ Run  ]` �?expect_accept锛屽洖褰掔幇�?caught�?3. **鎴戣嚜宸卞彂�?*锛氭湭璁剧疆鍙橀�?`flags=""` 鏃犲畧鍗紙�?fail-open锛屼絾鎷奸敊鍚嶄細闈欓粯锛夈�?   宸插�?`declare -p` 瀛樺湪鎬ф鏌ャ€?4. **X �?`-in`**锛歑 璇磋瘖鏂秷鎭敊锛�? 瀹炴祴涓嶅彲鏋勯€犮€備粛鎶?`*n*` 绉诲墠锛堝彧褰卞搷娑堟伅锛夈�?5. **Y2 �?Q4**锛歚-n` �?`-a/-A/-i` 浜掓枼浣嗕笌 `-r`/`-x` 鍙粍鍚堬紙`-nr`鈫抈*r*`銆乣-nx`鈫抈*n*`锛夈�?6. **鏀跺熬**锛歑 �?Y2 鍚勮嚜鐙珛鍚屾剰銆備笅涓€姝ヨ浆鐪熸満楠岃瘉娓呭崟锛堜�?UNVERIFIED锛夈�?楠岃瘉锛歀inux gate PASS 67/67锛沇in Release 69/69锛沇in Debug 69/69锛汳UT- 0�?
### �?73锛坄a540dcc`锛夆€斺�?鏇存�?-in 鏋勯€犲舰寮忔敞�?+ 13 鍙樺紓鐭╅樀澶嶇�?

1. **X 鏇存鎴戠殑 `-in` 璁烘�?*�?涓嶅彲鏋勯€?鍙甯﹁祴鍊煎舰寮忥紙`declare -in V=R`锛宺c=4锛夋垚绔嬶紱
   鏃犺祴鍊煎舰�?`declare -in V` 鍙瀯閫犱笖 `flags=-in`锛岃兘鍒拌揪瀹堝崼锛岃皟搴忓悗鎶?nameref 姝ｇ‘銆?   浠ｇ爜娉ㄩ噴宸茶ˉ鏋勯€犲舰寮忚�?+ "涓嶈鍥犳鍥為€€璋冨�?�?2. **13 鍙樺紓鐭╅樀瀹屾暣澶嶇幇**�?2 RED / 2 GREEN锛坆aseline + 宸茬櫥璁?DD_GAP锛夈�?3. **`CASE_BUILTIN` �?GREEN �?RED**锛氭湰鎵规柊鍔犵�?`[ Run  ]` 鎺㈤拡鍠傛贩鍚堝ぇ灏忓啓 RUN�?   椤哄甫闂悎浜嗚繖涓洸鐐癸紙涓婁竴�?tag=="RUN" �?tolower 璇箟绛変环锛夈�?4. **X 鐨勫叾浣欓獙璇佸鏍镐竴�?*锛歜lob 鍙屽悜涓€鑷存棤澶瑰甫锛涙湭璁剧疆瀹堝崼闆惰瑙﹀�?
   锛堢┖涓?`SEC_LOG=''` �?rc=0 涓嶈鎷︼紝unset �?rc=1锛夛紱鎺у埗娴佽祴鍊奸兘鍦ㄨ嚜妫€璋冪敤鍓嶃€?5. **鏀跺熬**锛歑 鏄庣�?鍚屾剰鏀跺熬"銆備笅涓€姝ヨ浆鐪熸満楠岃瘉娓呭崟�?楠岃瘉锛歀inux gate PASS 67/67锛沇in Release 69/69锛沇in Debug 69/69锛汳UT- 0�?
### �?74锛坄63e98c4`锛夆€斺�?rotate_logs 绌哄悗缂€缂洪櫡锛坧lan 閬楃暀椤癸�?

1. **缂洪�?*锛歚${d##*.}` �?`linux-gate-logs.` 寰楃┖涓诧紝`*[!0-9]*` 瀵圭┖涓蹭笉鍖归�?
   �?�?legacy 鐩綍琚鏁板苟鍒犻櫎锛岃繚鍙?legacy 姘歌繙淇濈暀"鐨勬敞閲婏紝杩樺悆鎺変竴涓厤棰濄€?   瀹炴祴锛? 鐩綍杞浆�?`linux-gate-logs.` 娑堝け銆?2. **淇�?*锛氱櫧鍚嶅崟鍖归�?`"$prefix".<digits>`锛堝厛鍙?basename�? 鏄惧�?`''|` 鎺掗櫎绌轰覆�?   淇悗涓や釜 legacy 鐩綍閮戒繚鐣欍€丳ID 鐩綍浠?5 涓�?3. **Rule 16**锛氬綋鍓?PASS锛涘洖閫�?`''|` 鍒嗘�?�?甯︾偣鐩綍姝讳�?= caught�?   锛堝垽鎹涓€鐗堟贩鍏?PID 鏁板�?4"瀵艰嚧璇姤 SURVIVED锛屾敼涓哄彧鐪嬭淇殑涓嶅彉閲忓悗姝ｇ‘銆傦級
4. **plan P1锛堝師鐢?ext4�?*�?*UNVERIFIED** 鈥斺�?WSL load 146锛屾帰娴嬭秴�?300s锛屽凡娓呯悊�?   鏋勫缓鐩綍宸插�?ext4锛屾簮鐮佸湪 9p锛涘睘鎬ц兘浼樺寲闈炴纭€ч棶棰樸€?楠岃瘉锛歀inux gate PASS 67/67锛堟棩蹇楃洰�?5 涓級锛沇in Release 69/69锛沇in Debug 69/69锛汳UT- 0�?
      [�?4 澶嶆牳鍏抽棴] D1-D4 鍏ㄩ儴宸插湪婧愮爜淇锛屽疄娴嬶細D1 order_engine.cpp:189-195 kNoOp 鍗曠嫭璁?noop 涓嶅啀璁″叆 unsupported�?253 涓鏉′欢�?truncated||failed>0||unknown_order_type锛堜笉鍚?unsupported锛夛紱闆嗘垚娴嬭�?test_order_engine.cpp:199 order_engine_patblt_bsnull_does_not_stop 鏂�?noop==1 && applied==1 && unsupported==0 涓斿悗缁?BS_SOLID 璁㈠崟浠嶇粯鍒讹�?239 order_engine_patblt_zero_size_noop 瑕嗙洊闆跺昂瀵搞€侱2 璁℃暟娉ㄩ噴 order_engine.h:48-53 涓庤涔変竴鑷淬€侱3 :242-251 default 娉ㄩ噴涓庤鏁颁竴鑷淬€�? 鎷煎�?greps �?render �?test_order_engine �?0 鍛戒腑銆?### �?92 鍚庯細浠撳簱鍙戝竷锛?026-11-08�?- 鐩爣锛氭妸鏈湴鍏ㄩ儴宸ヤ綔鍙戝竷�?GitHub锛堢敤鎴锋寚浠わ細鏂板缓鍏紑浠撳簱骞舵帹閫侊級�?- 姝ラ锛氭湰鍦版彁浜?�?澶囦�?bundle �?浠庡叏鍘嗗彶绉婚�?224MB �?`rea-ghidra-*`
  缂撳瓨锛坒ilter-branch锛夆�?鎺ㄩ�?master �?鏍￠獙杩滅�?- 楠岃瘉锛歚git ls-remote origin master` == 鏈�?HEAD锛沗gh api contents/<缂撳瓨鐩綍>`
  杩斿�?404锛沗.gitignore` �?`/rea-ghidra-*/`銆傜姸鎬?[x]
### �?93锛歳dpsnd Wave 鏍煎紡绱㈠紩鏍￠獙锛?026-11-08�?- 缂洪櫡锛歅laySample �?wFormatNo �?clamp锛岃秺鐣岀储寮曡闈欓粯褰撴渶鍚庝竴涓牸寮忔挱鏀俱€?- 鏂规锛欳heckWaveFormat 鍗曚竴瑙勫垯鎵€鏈夎�?+ 琚�?WaveInfo 鍚炴帀缁�?+ 涓嶅洖棣栧寘 Confirm�?- 楠岃瘉锛? 鏂版祴璇曪紱绾㈣�?3 tests/10 checks锛汳110/M111 鍙屽彉寮傦紱
  Debug/Release 鍏ㄩ�?0 error 0 warning锛涘奖鍝嶉潰 ctest 8/8銆傜姸鎬?[x]
- 澶嶆牳缁撹锛歳dpsnd 鏈嶅姟绔紙src/channel/rdpsnd_server.cpp锛変笉娑堣垂瀹㈡埛绔?wFormatNo�?  鍏舵牸寮忕瓫閫夊�?rdpsnd_server.cpp:227 闄勮繎鐨勬牎楠屽唴鍋氾紙16-bit PCM�?..2 ch銆佷笌閫氬憡鏍煎�?
  涓€鑷达級锛屾棤鍚岀被绱㈠紩缂洪櫡锛涘墿�?rdpsnd 缂哄彛浠嶆槸鐪熸満鏈嶅姟鍣ㄦ湭鍙戞祦锛堟湇鍔″櫒渚ч厤缃級銆?

## �?90:区域重绘 + 真双缓冲(DoubleBufferTurbo)(2026-11-08,用户拍板方案A)
两条硬要�?用户明确):
1. 重绘必须按变化矩阵区�?禁止整屏重绘。当�?orders 更新�?mark_all_dirty() 是违反点�?
2. 双缓冲加�?实现真正�?front/back DIB 交换�?

### 现状(证据)
- [READ:src/client/graphics.cpp:496] fast-path orders 应用�?coarse_dirty=true�?
- [READ:src/client/graphics.cpp:571] slow-path orders 应用�?mark_all_dirty()(注释"orders are not rect-addressed"=错误假设)�?
- [READ:src/render/order_engine.cpp:314-493] 每个 order 解析时已知矩�?n_left/n_top/n_width/n_height),�?OrderEngineResult 只回计数不回传矩形�?
- [READ:src/ui/window_win32.cpp:400-449] PresentRect 就地 RgbaToBgra 写单一 bits_,无缓冲交�?WM_PAINT(:898-900)从同一 DIB BitBlt�?
- 真机实测(--seconds 10 win32): dirty 1280x1024 恒为全尺�? renders=23、bitmap=0/orders=38/pointer=5�?

### 阶段
- [x] 阶段1 OrderEngine 回传精确脏区:TDD 红→�?OrderEngineResult �?has_dirty+dirty_rect;order_engine.cpp 并集�?applied order 裁剪矩形;kNoOp/unsupported/未知类型不并�?graphics.cpp:496/:571 改用 MarkSurfaceRectDirty;coarse 语义(palette/缓存缺失 MEMBLT)�?mark_all_dirty。验�?单测 OpaqueRect(10,20,30,40)→dirty{10,20,40,60};越界裁剪;�?order 并集;变异(并集改整�?翻红�?
- [x] 阶段2 RenderTo 精确区域合成:确认 RenderTo(dst,dirty) 已按 dirty 裁剪(读实�?不改);既有测试复核�?
- [x] 阶段3 真双缓冲 DoubleBufferTurbo:window_win32.cpp 增第二块 DIB(back):PresentRect �?back→swap→WM_PAINT �?front BitBlt;Resize/RecreateBitmap 同建两块�?front==back(拷贝一�?;D2D 路径不变。验�?结构守卫+真机截图对比;变异(�?swap)翻红�?
- [x] 阶段4 C0+全量+真机:C0 双配置零�?单套�?30s;全量 ctest Release 一�?基线108);真机 fps �?dirty 应变非全尺寸、renders 下降、画面正确无撕裂�?

### 写域(并行分工)
- 子代理甲:阶段1+2(include/rtsc/render/**、src/render/**、src/client/**、tests/test_orders*/test_graphics*)�?
- 子代理乙:阶段3(src/ui/window_win32.cpp、tests/test_ui.cpp 结构守卫)�?
- 主代�?CMake 收口、集成验证、变异复验、W8�?
- 互斥:甲不�?src/ui/,乙不�?src/render|src/client/�?

### 约束
- 单次命令 <60s(GUI �?--seconds 有界);禁止阻塞�?stdout�?
- 禁止 git checkout/reset/restore;禁止重启物理机�?
- TDD 红证先行 + 变异反证 + C0 双配�?+ 单套�?30s�?
- LSP 报错不可�?include path 问题),�?MSBuild 为准�?
## �?97:WASAPI loopback 音频后端(2026-11-25,已完�?
- [x] 证据文档 docs/spec/audio-capture-evidence.md(MS-Learn 权威�?+ READ 事实 + 定案 + TDD 计划)
- [x] src/audio/wasapi_loopback.cpp:整文�?#if defined(_WIN32);共享模式 loopback;GetBuffer/ReleaseBuffer 同线程成�?设备失效 fail-closed;EXTENSIBLE SubFormat 偏移 24;mix blob 完整保存;float32→int16 转换
- [x] audio_source.h:Stats{start_failed,device_lost,rejected} + CreateWasapiLoopbackSource()
- [x] rdpsnd_server.h/cpp:Start() 失败分支�?Poll() 均快照三车道
- [x] session_diag.h/cpp + tools/rtsc_server/diag_format.cpp:诊断�?capture(start_failed= device_lost= rejected=)
- [x] tools/rtsc_server/main.cpp:--audio wasapi(Win32 only)+ 启动预检 + UNAVAILABLE 日志 + usage
- [x] CMakeLists.txt:rtsc_audio 加源+ole32;rtsc_server_host �?rtsc_audio;rtsc_audio_source_tests �?RTSC_SOURCE_DIR
- [x] 测试:test_server_diag_format.cpp +2、test_audio_source.cpp +2(平台守卫/装配守卫);变异 M1/M2/M3 红→恢复�?
- [x] C0 双配置零�?全量 ctest 108/108;真机端到�?wave2 played received=yes
## �?98:RDPEAI 音频输入协议�?2026-11-25,已完�?
- [x] 证据文档 docs/spec/rdpei-evidence.md
- [x] include/rtsc/proto/rdpei.h + src/proto/rdpei.cpp:SNDIN_* 全部 7 �?PDU encode/parse、版本白名单{1,2}、NumFormats 长度一致、cbSize 客户端方向校验、IsSubsetOf、frame_bytes
- [x] rdpdr 设备�?DeviceType::kAudioInput / kRdpdrDtypAudioInput=0x10 / BuildDeviceListAnnounce 分支(DeviceData=0)
- [x] OnCreate 对音频输�?fail-closed(NOT_SUPPORTED,不分配句�?——C9 同型排查发现的真实缺�?
- [x] CMakeLists.txt:rtsc_proto 加源、rtsc_rdpei_tests + add_test(rdpei) + /W4 /WX
- [x] tests/test_rdpei.cpp(12/47/0)、tests/test_rdpdr_client.cpp(+2);变异 M4/M5/M6/M7 红→�?
- [x] C0 双配置零�?全量 ctest 109/109 passed 113.79s
- [ ] 后续批次:AUDIO_INPUT drdynvc 通道接线 + 客户�?WASAPI 采集设备 + 服务端录音汇;摄像�?RDPEV
## �?99:RDPEAI 客户端通道处理�?2026-11-25,已完�?
- [x] docs/spec/rdpei-channel-design.md
- [x] include/rtsc/channel/rdpei_client.h + src/channel/rdpei_client.cpp:状态机/版本/子集Formats/Open 校验/DataIncoming+Data/FormatChange/幂等 Reset/诊断计数
- [x] IAudioCaptureDevice::Supports() 能力查询(子集正确性所必需)
- [x] CMakeLists.txt:rtsc_urbrdc 加源、rtsc_rdpei_client_tests、add_test(rdpei_client)�?W4 /WX
- [x] tests/test_rdpei_client.cpp 8/59/0;变异 M8/M9/M10/M11 红→�?
- [x] C0 双配置零�?全量 ctest 110/110 passed 112.30s
- [ ] 后续批次:WASAPI 输入采集设备(Win32)+ GUI 接线(--microphone opt-in)+ 录音�?sink 落盘/回环);摄像�?RDPEV
## �?00:RDPEAI 通道关闭后重�?2026-11-25,已完�?
- [x] 红证用例:通道关闭→停采集;�?handler 重启→重建通道+重开设备
- [x] src/channel/rdpei_client.cpp:OnChannelClosed �?started_=false(C9 同型,对齐 rdpusb_client.cpp:157)
- [x] 夹具修正:AcceptCreatedChannel(expect_id)、ServerCloses;FindForChannel 最后匹配语义确�?
- [x] 变异 M12 红→恢复�?C0 双配置零�?全量 ctest 110/110 passed 107.34s
- [ ] 后续批次:WASAPI 输入采集设备(eCapture)+ GUI --microphone 接线 + 录音�?摄像�?RDPEV
## �?01:RDPEAI 畸形帧诊断路径覆�?2026-11-25,已完�?
- [x] 用例:非法 Version→malformed 计数;角色倒置(DataIncoming/Data)→malformed 计数
- [x] 变异 M13a/M13b 反证;C0 双配置零�?全量 ctest 110/110 passed 95.66s
- [ ] 后续批次:WASAPI 输入采集设备(eCapture)+ GUI --microphone + 录音�?摄像�?RDPEV(proto 层先�?
## �?02:RDPEAI 接线到会话层(2026-11-25,已完�?
- [x] Client seam:SetChannelSender/InstallAudioInput/StartAudioInput/audio_input_attached
- [x] src/client/client.cpp:DrdynvcClient+RdpeiClient 装配、入站路由、SendFn 分片、重装清�?
- [x] CMakeLists.txt:rtsc_client �?rtsc_urbrdc
- [x] connection_driver.h:DeliverChannelPduForTest/SeedStaticChannelsForTest
- [x] test_client.cpp +2 用例(装配路由、fail-closed);变异 M14a/M14b 反证
- [x] C0 双配置零�?全量 ctest 110/110 passed 102.94s
- [ ] 后续批次:GUI(rtsc_gui main.cpp)调用 InstallAudioInput + --microphone 开�?WASAPI 输入采集设备;摄像�?USB RDPDR 设备枚举
## �?03:GUI --microphone 接线(2026-11-25,已完�?
- [x] mstsc_args.h/cpp:microphone_redirect 形参 + kAudioInputChannelName="drdynvc"
- [x] main.cpp:--microphone[=true|false]、MakeDriver 形参、会话内 InstallAudioInput/StartAudioInput(NoCaptureDevice fail-closed)、usage
- [x] test_mstsc_args.cpp +1 用例;变异 M15a/M15b 红→�?C0 双配置零�?全量 ctest 110/110 passed 97.78s
- [ ] 后续批次:WASAPI eCapture 输入采集设备(替换 NoCaptureDevice,打通真实麦克风);摄像�?USB RDPDR 枚举
## �?04:RDPEAI 采集泵接入会话循�?2026-11-25,已完�?
- [x] Client::PumpAudioInput()(�?nullptr 守门;RdpeiClient::Poll 自守 kStreaming)
- [x] tools/rtsc_gui/main.cpp 会话循环每轮调用
- [x] test_client.cpp +2 用例(附着泵流/未附着空转)+ 夹具三陷阱修�?
- [x] 变异 M16b 反证;M16a 判为 C12 冗余并移�?C0 双配置零�?全量 ctest 110/110 passed 100.07s
- [ ] 后续批次:WASAPI eCapture 输入采集设备(替换 NoCaptureDevice);摄像�?USB RDPDR 枚举
## �?05:WASAPI 输入采集设备(2026-11-25,已完�?
- [x] wasapi_capture.h/.cpp:默认输入端点、共享模式、int16 输出、专用采集线程、fail-closed
- [x] CMake:rtsc_audio 加源、rtsc_wasapi_capture_tests、add_test(wasapi_capture)�?W4 /WX
- [x] GUI:WasapiDevice 桥接(替换 NoCaptureDevice),平台分支
- [x] test_wasapi_capture.cpp 2/12/0;变异 M17a/M17b 红→�?C0 双配置零�?全量 ctest 111/111 passed 106.03s
- [ ] 后续批次:真实服务�?RDPEAI 端到�?录音汇落�?回环);摄像�?USB RDPDR 枚举
## �?06:摄像头重定向(2026-11-25,已完�?
- [x] usb_device.h:IsCameraDevice(device_class==0x0E / hardware_ids / compatibility_ids)
- [x] usb_win32.cpp:ReadDeviceInfo 读接�?bInterfaceClass
- [x] GUI --camera[=true|false]/camera_only/门禁/过滤/usage
- [x] test_rdpusb.cpp +1 用例(hw_only 补强);变异 M18a/M18b 红→�?C0 双配置零�?全量 ctest 111/111 passed 101.39s
- [ ] 后续批次:真实 UVC 摄像头真机验�?连接对话�?--camera/--microphone;真实服务�?RDPEAI/USB 端到�?
## �?07:连接对话框麦克风/摄像�?2026-11-25,已完�?
- [x] mstsc_args:BuildStaticChannelNames/NeedsDynamicChannelTransport +camera_redirect;ConnectionRequest/DialogDraft +microphone/camera;ConnectionRequestToArgs 显式开�?
- [x] connect_dialog_model 全链�?connect_dialog_win32 两控�?布局+debug 字段
- [x] main.cpp:MakeDriver �?camera_switch、传输门、枚举器门禁 UsbGateEnabled(usb_spec) || camera_switch
- [x] 测试 +3;变异 M19a/M19b 红→�?C0 双配置零�?全量 ctest 111/111 passed 97.51s
- [ ] 后续:真机 UVC 摄像�?真实服务�?RDPEAI/URBDRC 端到�?音频汇落�?回环
## �?08:RDPEAI 采集落盘 WAV(2026-11-25,已完�?
- [x] wav_recorder.h/.cpp:44B �?长度回写/整帧校验/空块 no-op/UTC 命名
- [x] RdpeiClient::set_recorder/recording_path;Open 按协商格式武�?Poll 写入=服务端收�?
- [x] GUI --record-microphone + usage;CMake rtsc_wav_recorder 全平台构�?+ 测试
- [x] 测试 4/42/0 �?12/95/0;变异 M20a/M20b 红→�?C0 双配置零�?全量 ctest 112/112 passed 91.35s
- [ ] 后续:真机麦克�?真实服务�?RDPEAI 端到端出 WAV;音频后端其余�?采样率转�?音量)

## �?10:缺凭据对话框资源三态合�?2026-11-26,完成)
- [x] ApplyDialogToggle(int,bool) 纯函�?mstsc_args.h/.cpp):0=保留,1/=2/双向覆盖
- [x] main.cpp dialog_clipboard/audio/microphone/camera 四态变�?+ 回填块读�?- [x] clipboard_redirect/audio_redirect 声明处经 ApplyDialogToggle 合并;microphone/camera switch 回填块内合并
- [x] 单测 mstsc_dialog_toggle_merges_into_the_redirect_flag(6 断言)+ 结构守卫 connection_dialog_credential_repair_merges_resource_toggles
- [x] 变异 MUT1/MUT2/MUT3 全红后恢复绿;C0 双配�?0 error 0 warning;mstsc 26/169/0, dialog 25/153/0, ui 85/495/0
- [ ] 后续:�?UVC 摄像�?真机验证 RDPEAI/URBDRC 菜单�?音频录制停止/开�?
## �?11:无目标重�?recognise_options �? toggle 拆槽错位(2026-11-26,完成)
- [x] 4 �?--clipboard= / --audio= / --microphone / --camera) remember 改记住完�?argv token
- [x] 结构守卫 connection_dialog_toggle_options_survive_reentry(裸名拆分缺席 + 完整 remember 存在)
- [x] 变异 MUT(camera 回退拆槽) 红→恢复�?C0 双配�?0 error 0 warning;connection_dialog 26/165/0, mstsc_args 26/169/0, ui 85/495/0
- [ ] 后续:�?UVC 摄像�?真机验证 RDPEAI/URBDRC 菜单�?音频录制停止/开�?
## �?12:连接对话�?debug 通道 JSON 转义往返修�?2026-11-26,完成)
- [x] JsonExtractString(body,name) 纯函�?connect_dialog_model.h/.cpp):key 词边�?+ 完整 JSON unescape(\" \\ \n \uXXXX) + 未闭合返回空
- [x] win32 ExtractString 改薄委托;test +1 用例(connection_dialog_json_extract_handles_escaped_quotes)
- [x] 变异(MUT && false 使转义分支不可达) 3 �?-> 恢复�?connection_dialog 27/170/0;C0 双配�?0 error 0 warning
- [ ] 后续:�?UVC 摄像�?真机验证 RDPEAI/URBDRC 菜单�?音频录制停止/开�?
## �?13:JSON 解析器空白容忍回归修�?2026-11-26,完成)
- [x] JsonExtractString key 边界前先回退空白;新增 connection_dialog_json_extract_tolerates_space_after_comma(空格/全对�?紧凑三形�?
- [x] 真机验证:--ui-debug-port + Python POST,带空格切�?ok、value "a\"b" 存为 a"b、切回免�?ok
- [x] 变异(删空白回退) 3 �?-> 恢复�?28/174/0;C0 双配�?0 error 0 warning;影响�?5 套件全绿
- [ ] 后续:�?UVC 摄像�?真机验证 RDPEAI/URBDRC 菜单�?音频录制停止/开�?## �?14:连接对话框以�?GUI 四缺陷修�?2026-11-26,完成)
- [x] P1 全屏无出�?ConnectionBar + kRestore 按钮 + ESC 退�?restore/ESC 交互测试 + 变异 MUT1/MUT2/MUT5
- [x] P2 连接信息对话框折叠按钮飞�?kCollapsedClientHeight 96�?24 + PlaceButton 重排 + 结构守卫
- [x] P3 DPI 丢连接栏状�?重建后恢�?fullscreen/pinned(结构守卫)
- [x] P4 连接信息对话框父窗口 nullptr �?windows[wi]->native_handle()
- [x] C0 双配�?0 error 0 warning;ui 89/524/0;影响面全�?
- [ ] 后续:P5 多窗�?WinKey 状态不一�?/multimon 各窗�?1:1 状态同�?�?UVC;真机验证 RDPEAI/URBDRC
## �?15:/multimon 会话级菜单状态广�?2026-11-26,完成)
- [x] 6 �?SetViewMenuState/SetWinKeyMode �?for 广播(初始�?连接�?全屏/WinKey/智能�?zoom)
- [x] 结构守卫 gui_broadcasts_view_state_to_all_windows(�?per-window + 要广�?
- [x] 红证(未修�?6 �?�?修复�?变异(WinKey 回退 per-window)2 �?�?恢复�?
- [x] C0 双配�?0 error 0 warning;ui 90/530/0;影响面全�?
- [ ] 后续:�?UVC 摄像�?真机验证 RDPEAI/URBDRC 菜单�?音频录制停止/开�?多窗口下 zoom 每条命令的语义复�?标题/缩放 per-window vs menu_state 广播已分�?待真机确�?
## �?16:debug 通道静默截断 + tls 复选框值语�?2026-11-26,完成)
- [x] 缺陷1:scancode(1..255)/button(1..5) 范围校验;坐标已由 desktop 校验覆盖(自查回退冗余)
- [x] 缺陷2:tls field 接受 "1"/"true" �?"0"/"false",与模�?SetField 及资源分支同�?
- [x] 测试先红(13+2 checks)�?修复�?变异 MUT1/2/3 全红→恢复绿
- [x] C0 双配�?0 error 0 warning;gui_debug 72/296/0、connection_dialog 29/177/0;影响面全�?
- [ ] 后续:审计 reported main.cpp:2690(multi_window 判定)未核实待下轮;�?UVC;真机验证 RDPEAI/URBDRC;音频录制停止/开�?
## �?16c:连接对话框复选框整体失效 + 无目�?--tls-insecure 丢失(2026-11-27,完成)
- [x] 缺陷A:BM_* �?owner-draw 复选框无效 �?checked_[] 成员 + IsChecked/SetChecked;8 处写�?点击/绘制/collect/dialog_state 全部迁移
- [x] 缺陷B:无目标路�?initial �?tls_insecure �?�?seed;守卫限定 prefill..dialog 区间
- [x] 实机验证:tls=1/0、clipboard=1�?-tls-insecure 初始化全通过
- [x] 变异 MUT1/2 红→恢复�?connection_dialog 31/188/0;C0 双配�?0 error 0 warning;影响面全�?
- [ ] 后续:复用「owner-draw 控件状态必须走 owner」判据排查其他自绘控�?连接栏按�?选项�?pin 状�?;�?UVC;真机验证 RDPEAI/URBDRC;音频录制
## �?17:会话 UI 状态同步四缺陷(2026-11-27,完成)
- [x] A:pin 点击无重�?�?SetPinned �?InvalidateBar();守卫 block 断言;MUT-A �?
- [x] B:/multimon 重建�?win-key/标题/全屏 �?重建后重�?守卫 clear 后断言;MUT-B 2 �?
- [x] C:活动 ID 每秒再生 �?SessionInfoInput.activity_id 覆盖 + collect �?client.activity_id();行为测试;MUT-C �?
- [x] D:input_forwarded �?0 �?窗口转发路径计数 + 快照填充;守卫;MUT-D �?
- [x] 变异反证四缺陷全红→恢复�?C0 双配�?0 err 0 warn;影响面全�?
- [ ] 后续:/multimon 各窗�?Win 键路由一致�?多窗口下 win_key 应一致但每窗口独立路�?——审计判定较低严重度,待观�?�?UVC;真机 RDPEAI/URBDRC;音频录制
## �?18:会话运行环路三缺�?2026-11-27,完成)
- [x] 缺陷1:WavRecorder UAF(--microphone+--record-microphone 双开必现)�?recorder 提升会话作用�?守卫 decl<mic;MUT-1 �?
- [x] 缺陷2:view_dirty 全量矩取了目�?窗口)尺寸而非�?桌面/union)�?改用 graphics().surface();守卫;MUT-2 3 �?
- [x] 缺陷3:RDPEAI 重连�?Reset �?重连块加 audio_input()->Reset();守卫;MUT-3 �?
- [x] 缺陷4/5 记录(节流失效/重连 sleep 阻塞):审计判定�?锁屏无法验证,不升�?
- [x] C0 双配�?0 err 0 warn;影响�?10 套件全绿;变异三红恢复三绿
- [ ] 后续:�?UVC 摄像�?�?06/807 已核心完�?仅余真机);真机验证 RDPEAI/URBDRC;重连 sleep_for 改非阻塞(锁屏后验);/multimon 多窗�?zoom 语义真机确认
## �?19:重连退避可中断(2026-11-27,完成)
- [x] 缺陷5:重连 sleep_for(最�?15s)阻塞消息�?�?250ms 小步 + all_closed 检�?+ 重建前早退;守卫;MUT �?
- [x] C0 双配�?0 err 0 warn;影响�?10 套件全绿
- [ ] 后续:�?UVC 摄像�?�?06/807 已核心完�?仅余真机);真机验证 RDPEAI/URBDRC;/multimon 多窗�?zoom 语义真机确认;真机断网重连(可中断退�?验证
## �?20:CLI/.rdp 解析六缺�?2026-11-28,完成)
- [x] P0:--clipboard=true 误当 false(a[9]→a[11]);实机 save-rdp :1;MUT-P0 �?
- [x] P1a:未知 --xxx 落入位置参数 �?catch-all;实机 --bogus rejected;MUT-P1a �?
- [x] P1b:前缀碰撞(camera/microphone/record-microphone)�?精确匹配;实机 --camerafoo rejected;MUT-P1b �?
- [x] P1c:---/value 形态不对称 �?�?P1a catch-all 消化
- [x] P1d:.rdp alternate shell 解析丢弃 �?seed 到局�?MUT-P1d �?
- [x] P2a:save-rdp audiomode 不反�?--no-audio �?audio_redirect?0:1;实机 :1;MUT-P2a �?
- [x] P2b:缺凭据宽高色深丢�?�?回填;MUT-P2b �?
- [ ] P3:usage 不一�?atol 垃圾�?--redirect-com 文案/未列参数)�?低危,待后�?
- [x] 6 变异全红→恢复绿;C0 双配�?0 err 0 warn;影响�?11 套件全绿;实机验证 5 �?
- [ ] 后续:�?UVC 摄像�?仅余真机);真机验证 RDPEAI/URBDRC/多窗�?zoom;.rdp alternate shell 真机 RemoteApp 验证
## �?21:P3 usage/atol 收尾(2026-11-28,完成)
- [x] --frames/--seconds atol 垃圾�?�?ParseNonNegativeLong 严格解析;实机 abc/10x rejected;MUT �?
- [x] usage 文案修正(--redirect-com 错抄"and exit")+ 补列 --shell/--drives/--relay/--ui-debug-port/--clipboard;实机 --help 全含;MUT �?
- [x] 2 守卫 + 2 变异;C0 双配�?0 err 0 warn;影响�?11 套件全绿
- [ ] 后续:�?UVC(仅余真机);真机 RDPEAI/URBDRC/多窗�?zoom/RemoteApp alternate shell;批次�?P3 全部闭合,CLI/.rdp 解析面完�?
## �?22:G1 PresentRect 坐标系缺�?2026-11-28,部分完成)
- [x] G1:RenderTo �?present_out(目标矩形)+ GUI PresentRect 用之;守卫/行为测试 + 变异红→�?
- [ ] G2:RDPGFX 离屏/主面 origin 平移统一(仅主面带 -origin)�?需协议考据,待下�?
- [ ] G3:订单坐标�?origin 平移(多显示器�?origin 与位图错�?�?需组合测试,待下�?
- [x] 影响�?8 套件全绿;C0 双配�?0 err 0 warn
- [ ] 后续:�?UVC(仅余真机);G2/G3 定案;真机 RDPEAI/URBDRC/多窗�?zoom/RemoteApp
## �?22-G2:RDPGFX 离屏 surface 坐标本地�?2026-11-28,完成)
- [x] 权威考据 [MS-RDPEGFX] 坐标 surface-local + 代码内证(SurfaceToSurface/CacheToSurface �?origin)
- [x] TargetOriginX/Y helper(主面�?离屏不减) + 10 函数 20 处替�?
- [x] 红证 graphics_offscreen_wire_uses_surface_local_dest_coords(�?origin + 离屏)
- [x] 变异(G2 无条件减 origin �?�?恢复�?;C0 双配�?0 err 0 warn;影响�?8 套件全绿

## �?22-G3:orders 坐标未平�?origin(待下�?
- [ ] OrderEngine �?origin 成员;Apply Blit/dirty 全平�?10+ �?;新红�?�?origin orders 落位)
- [ ] 需评估 order_engine 通用�?测试多零 origin,只加成员不改默认不离轴承)
- [ ] 后续:真机 RDPEAI/URBDRC/多窗�?zoom/RemoteApp(锁屏待办)
## �?22-G3:orders 坐标 origin 平移(2026-11-28,完成)
- [x] OrderEngine.SetSurfaceOrigin + orders_apply 全函�?origin 参数(默认0,�?origin 测试不变)
- [x] AccumulateDirty / MemBlt / Mem3Blt / BlitWithRop / PatBlt 全平�?
- [x] graphics.cpp fast/slow Apply �?SetSurfaceOrigin
- [x] 红证(双轴�?origin DstBlt �?GOB(101,22))+ 变异(G3 忽略 origin→红;恢复�?
- [x] C0 双配�?0 err 0 warn;影响�?8 套件全绿
- [x] **�?22 三缺�?G1/G2/G3 全部闭合**
- [ ] 后续:真机 RDPEAI/URBDRC/多窗�?zoom/RemoteApp(锁屏待办);UVC
## �?23:GUI 会话生命周期(P1a/P1b/P2 完成,�?P2 待续)
- [x] P1a: 重连失败僵尸空转 �?Reconnect 失败 break(�?transport 重建失败一�?
- [x] P1b: 连接失败零反�?�?MessageBoxW 弹错
- [x] P2: WM_CLOSE 悬挂 hwnd_ 双销�?�?置空
- [x] 3 守卫 + 3 变异红→�?C0 双配�?0 err 0 warn;影响�?8 套件全绿
- [ ] 状态栏/连接条三�?连接�?已连�?断开)文本+图标(功能缺口,用户可感�?
- [ ] "断开"菜单多屏只关一�?�?关全�?会话语义)
- [ ] 主循环修�?closed_ 死窗�?surface()/RenderMonitorTo 空转)
- [ ] 同步握手冻结消息�?30s 不可取消 �?异步握手(follow-up)
- [ ] 重连退避期�?GUI 指示 + 耗尽退出提�?
- [ ] 对话�?kConnecting/kFailed 死代�?�?接线或删�?
- [ ] 真机(锁屏待办):RDPEAI/URBDRC/多窗�?zoom/RemoteApp/UVC
## �?23b:会话生命周期 P2 �?死窗口空�?+ 断开广播,完成)
- [x] P2a: 事件/渲染循环跳过 closed 死窗�?两处)
- [x] P2b: kCmdDisconnect 新增 + 菜单接线 + main 广播全关(多屏"断开"关全�?
- [x] 2 新守�?+ 1 守卫更新 + MUT-A/B 红→�?C0 双配�?0 err 0 warn;影响�?7 套件全绿
- [ ] 状态栏/连接条三�?连接�?已连�?断开)文本+图标(用户可感�?
- [ ] 同步握手冻结消息�?30s 不可取消 �?异步握手(follow-up)
- [ ] 重连退避期�?GUI 指示 + 耗尽退出提�?
- [ ] 对话�?kConnecting/kFailed 死代�?�?接线或删�?
- [ ] 真机(锁屏待办):RDPEAI/URBDRC/多窗�?zoom/RemoteApp/UVC
## �?24:GUI 通道功能(P1a/P1b/RTT 完成,�?P2 待续)
- [x] P1a: cliprdr 二次文件复制失效 �?OnFormatList auto-request 文件列表;行为测试更新 + MUT 红→�?
- [x] P1b: 剪贴板落盘失败静�?�?printf 反馈 + 守卫 + MUT
- [x] RTT: NoteInputSent 两处接线 + 守卫 + MUT
- [x] C0 双配�?0 err 0 warn;影响�?8 套件全绿
- [ ] P2: 全部功能诊断 stdout-only �?GUI 状态栏/连接�?三态文�?
- [ ] P2: 音频 waveOut→WASAPI + 设备缺失告知
- [ ] P2: USB 热插�?WM_DEVICECHANGE + OnDeviceAdded/Removed 通知
- [ ] P2: 设备宣布拒绝结果码暴�?rdpdr device_replies_ getter)
- [ ] P2: 无效盘符/COM/打印机静�?�?GUI 告知
- [ ] P3: 对话框加驱动�?串口/打印开�?智能卡菜单真切换
- [ ] 真机(锁屏待办):RDPEAI/URBDRC/multimon zoom/RemoteApp/UVC
## �?25:rdpdr 设备拒绝结果码暴�?完成)
- [x] TakeRejectedDeviceReports getter + OnDeviceReply �?0 push + main 打印(dos_name 映射)
- [x] 行为测试 + MUT 红→�?C0 双配�?0 err 0 warn;影响�?5 套件全绿
- [ ] P2: 全部功能诊断 stdout-only �?GUI 状态栏/连接�?三态文�?
- [ ] P2: 音频 waveOut→WASAPI + 设备缺失告知
- [ ] P2: USB 热插�?WM_DEVICECHANGE + OnDeviceAdded/Removed 通知
- [ ] P2: 无效盘符/COM/打印机静�?�?GUI 告知
- [ ] P3: 对话框加驱动�?串口/打印开�?智能卡菜单真切换;kConnecting/kFailed 接线
- [ ] 真机(锁屏待办):RDPEAI/URBDRC/multimon zoom/RemoteApp/UVC
## �?26:USB 热插�?reconcile(完成)
- [x] rdp_usb_client 3 getter + 行为测试;main 每帧 diff(新增 announce + 拔出 RemoveDevice);usb_devices_added 一次性门删除
- [x] usb_reconcile 纯函�?+ 测试 target;守卫更新 + 4 变异红→�?C0 双配�?影响面全�?
- [ ] P2: 全部功能诊断 stdout-only �?GUI 状态栏/连接�?三态文�?
- [ ] P2: 音频 waveOut→WASAPI + 设备缺失告知
- [ ] P2: 无效盘符/COM/打印机静�?�?GUI 告知
- [ ] P3: 对话框加驱动�?串口/打印开�?智能卡菜单真切换
- [ ] 真机(锁屏待办):RDPEAI/URBDRC/multimon zoom/RemoteApp/UVC
## �?27:GUI 窗口标题连接三�?完成)
- [x] WindowConnectionState + WindowTitleText �?4 �?main 接线(初建 kConnecting,渲染入口 kConnected)
- [x] 行为测试 +3;守卫(gui_window_title_reflects_connect_state)+3 变异红→�?C0 双配�?影响面全�?
- [ ] P2: 全部功能诊断 stdout-only �?GUI 状态栏/连接�?不在窗口标题�?剩余诊断文本)
- [ ] P2: 音频 waveOut→WASAPI + 设备缺失告知(锁屏真机待办,改造面大单�?
- [ ] P2: 无效盘符/COM/打印机静�?�?GUI 告知
- [ ] P3: 对话框加驱动�?串口/打印开�?智能卡菜单真切换
- [ ] 真机(锁屏待办):RDPEAI/URBDRC/multimon zoom/RemoteApp/UVC
## �?28:无效盘符/COM/打印机静�?�?GUI 告知(完成)
- [x] UnmatchedDrives 纯函�?inline)+ 测试;main warning 接线;守卫 + 2 变异红→�?C0 双配�?影响面全�?
- [ ] P2: 全部功能诊断 stdout-only �?GUI 状态栏/连接�?不在窗口标题�?剩余诊断文本)
- [ ] P2: 音频 waveOut→WASAPI + 设备缺失告知(锁屏真机大改造单�?
- [ ] P3: 对话框加驱动�?串口/打印开�?智能卡菜单真切换
- [ ] 真机(锁屏待办):RDPEAI/URBDRC/multimon zoom/RemoteApp/UVC
## �?29:智能卡菜单真切换(完成)
- [x] �?DisableSmartCard/smartcard_enabled/device_announce_count;EnableSmartCard 运行�?count=1 announce、disable remove
- [x] main 菜单真切�?2 行为测试 + 守卫 + 3 变异红→�?C0 双配�?影响面全�?
- [ ] P2: 音频 waveOut→WASAPI + 设备缺失告知(锁屏真机大改造单�?
- [ ] P2: 剩余诊断文本进一步入 GUI 状态栏
- [ ] P3: 对话框加驱动�?串口/打印开�?
- [ ] 真机(锁屏待办):RDPEAI/URBDRC/multimon zoom/RemoteApp/UVC/智能卡热切换
## �?30:连接对话框驱动器/串口/打印机开�?完成)
- [x] ConnectionRequest/DialogDraft 三字段三�?SetField/Field/Seed/BuildRequest 全链;args 输出 --drives=ALL|--no-drives / --redirect-com|--no-redirect-com / --redirect-printers|--no-redirect-printers;main 已支�?--no-redirect-com/--no-redirect-printers 显式关闭
- [x] Win32 第三行资源控�?kDrivesBox/kComBox/kPrintersBox y420 h22)+ owner-draw 标签 + JSON 状�?+ initial_ 回填 + CollectFromControls
- [x] 布局 DialogContentBottom(kPassword)=442;2 行为测试 + 守卫 + 3 变异红→�?C0 双配�?影响面全�?- [ ] P2: 音频 waveOut→WASAPI + 设备缺失告知(锁屏真机大改造单�?
- [ ] P2: 剩余诊断文本进一步入 GUI 状态栏
- [ ] P3: 对话框资源开关扩展到 USB 设备列表选择
- [ ] 真机(锁屏待办):RDPEAI/URBDRC/multimon zoom/RemoteApp/UVC/智能卡热切换

## �?31:无密码页幽灵资源�?完成)
- [x] UpdateTabVisibility 隐藏列表�?drives_/com_/printers_;红证(3 断言)→修复→变异红→�?- [x] 模型侧锁�?无密码页 SetField("drives"...) 不进请求(0/0/0)
- [x] C0 双配�?0 err 0 warn;影响�?connection_dialog 34/229、mstsc_args 27/181、ui 116/624、gui_debug 72/296、ui_debug 17/51、drive_enum 10/52 全绿
- [ ] P2: 音频 waveOut→WASAPI + 设备缺失告知(锁屏真机大改造单�?
- [ ] P2: 剩余诊断文本进一步入 GUI 状态栏
- [ ] P3: 对话框资源开关扩展到 USB 设备列表选择
- [ ] 真机(锁屏待办):RDPEAI/URBDRC/multimon zoom/RemoteApp/UVC/智能卡热切换

## �?32:--drives 重入错位(完成)
- [x] main �?--drives 分支改为 remember_option(a) 完整 token;红证 2 断言→修复→变异红→�?- [x] 守卫测试扩展覆盖 drives 拆分形式与完整形�?数组按源码顺序前向扫�?
- [x] 真机端到�?首轮 --drives=ALL --bpp 16 �?对话框重入后仍正确解析并连到目标(无位置错位报�?
- [x] C0 双配�?0 err 0 warn;影响�?connection_dialog 34/233 全绿
- [ ] P2: 音频 waveOut->WASAPI + 设备缺失告知(锁屏真机大改造单�?
- [ ] P2: 剩余诊断文本进一步入 GUI 状态栏
- [ ] P3: 对话框资源开关扩展到 USB 设备列表选择
- [ ] 真机: RDPEAI/URBDRC/multimon zoom/RemoteApp/UVC/智能卡热切换

## �?33:凭据补全对话框丢弃三资源开�?完成)
- [x] main 凭据补全路径�?drives/com_ports/printers 合并,收敛为纯函数 MergeDialogLocalResources(三�?0/1/2)
- [x] 行为测试 mstsc_dialog_local_resources_merge_three_state(unset/on/off/mixed/garbled 五组)
- [x] 变异:wirecard 被忽略→�?2;com 反转→红 5;等价变异体被识别并换用行为变�?- [x] 真机:无凭据目标触发该对话�?勾选驱动器/打印机、串口关,正常进入连接
- [x] C0 双配�?0 err 0 warn;影响�?mstsc_args 28/196、connection_dialog 35/238、ui 116/624 全绿
- [ ] P2: 音频 waveOut->WASAPI + 设备缺失告知(锁屏真机大改造单�?
- [ ] P2: 剩余诊断文本进一步入 GUI 状态栏
- [ ] P3: 对话框资源开关扩展到 USB 设备列表选择
- [ ] 真机: RDPEAI/URBDRC/multimon zoom/RemoteApp/UVC/智能卡热切换

## �?34:TCP 传输失败�?GUI 提示(完成)
- [x] main CreateSessionTransport 失败路径�?MessageBoxW(与原 Client::Connect 失败一�?;printf 文案统一�?connection failed
- [x] 红证 2 断言→修复→变异红→�?既有守卫 gui_connection_failure_shows_a_message_box 同步通过(取首�?connection failed �?return 1)
- [x] 真机:127.0.0.1:1 失败后弹�?"RTSC: connection failed" 模态框(窗口枚举证据)
- [x] C0 双配�?0 err 0 warn;影响�?ui 116/624、connection_dialog 36/242、mstsc_args 28/196 全绿
- [ ] P2: 音频 waveOut->WASAPI + 设备缺失告知(锁屏真机大改造单�?
- [ ] P2: 剩余诊断文本进一步入 GUI 状态栏
- [ ] P3: 对话框资源开关扩展到 USB 设备列表选择
- [ ] 真机: RDPEAI/URBDRC/multimon zoom/RemoteApp/UVC/智能卡热切换

## �?35:.rdp 双击预填 host:port 未拆�?完成)
- [x] no-target 对话�?Seed 前用 ParseMstscEndpoint �?full address;host/port 分开
- [x] 行为测试(mstsc_rdp_full_address_splits_host_and_port)+ main 守卫(拆分活路�?禁用 false && 变异)
- [x] 变异:if (false && ...) 守卫红→恢复�?默认色深回归�?1
- [x] 真机:--rdp-file 双击�?host=1.2.3.4 port=3390 正确拆分(dialog_state 验证)
- [x] C0 双配�?0 err 0 warn;影响�?mstsc_args 30/212、connection_dialog 37/248、rdp_file 27/189 全绿
- [ ] P2: 音频 waveOut->WASAPI + 设备缺失告知(锁屏真机大改造单�?
- [ ] P2: 剩余诊断文本进一步入 GUI 状态栏
- [ ] P3: 对话框资源开关扩展到 USB 设备列表选择
- [ ] 真机: RDPEAI/URBDRC/multimon zoom/RemoteApp/UVC/智能卡热切换

## �?36:重连耗尽无断开提示(完成)
- [x] reconnect exhausted 分支�?kDisconnected 标题 + MessageBox(连接丢失原因)
- [x] 红证 2 断言→修复→变异(去标题切�?�?2→恢复绿;�?MUTANT 残留
- [x] C0 双配�?0 err 0 warn;影响�?connection_dialog 38/252、mstsc_args 30/212、ui 116/624 全绿
- [ ] P2: 音频 waveOut->WASAPI + 设备缺失告知(锁屏真机大改造单�?
- [ ] P2: 剩余诊断文本进一步入 GUI 状态栏
- [ ] P3: 对话框资源开关扩展到 USB 设备列表选择
- [ ] 真机: RDPEAI/URBDRC/multimon zoom/RemoteApp/UVC/智能卡热切换

## �?37:音频重定向但无播放设备时静默(完成)
- [x] session active �? audio_redirect && !audio_sink->ok() �?"RTSC: audio unavailable" 一�?- [x] 红证 3 断言(音频未报�?→修复→变异(false)�?2→恢复绿;无残�?- [x] C0 双配�?0 err 0 warn;影响�?connection_dialog 39/257、mstsc_args 30/212、ui 116/624、view 71/7597 全绿
- [ ] P2: 音频 waveOut->WASAPI (锁屏真机大改造单�?本批已完�?设备缺失告知"部分)
- [ ] P2: 剩余诊断文本进一步入 GUI 状态栏
- [ ] P3: 对话框资源开关扩展到 USB 设备列表选择
- [ ] 真机: RDPEAI/URBDRC/multimon zoom/RemoteApp/UVC/智能卡热切换


## �?38(串口/打印机缺失提�?[x] �?39(diag_format 锚修�?[x] �?40(USB 缺失提示)[x]
- 待续: P2 音频 WASAPI / P2 诊断入状态栏 / P3 USB 列表 / 真机�?

## �?41: 驱动器重定向缺失静默提示(完成)
- MissingResourcesNote �?参数 drives_missing + 会话汇�? 变异�?->恢复�? Release+Debug 0err0warn; 31/227; 影响�?4 套件全绿。详�?process.md�?
## 待续候�?按优先级)
- P2: 音频 WASAPI 后端(当前 WaveOut + NullAudioSink)
- P2: 诊断信息入状态栏(现有 diag 输出仅日�?
- P3: USB 设备列表选择(重定向非全量)
- 真机�? 拖放/音频双向实际验证(已有 W5 未验证标�?

## ��844: �� Windows printf ͬ��ȱ�ڲ���(���)
- [x] main.cpp #else ��֧�� drives/usb/usb_none ���� printf(3036-3041),�� MissingResourcesNote ͬԴ����
- [x] ���� 5 ����(2 ������+3 printf �ı�),����ɾ drives �� -> �� 1 failed -> �ָ���
- [x] C0 Release+Debug 0err0warn;connection_dialog 44/286��ui 116/624��mstsc_args 32/235 ȫ��
- ����: P2 ��Ƶ WASAPI / P2 �����״̬�� / P3 USB �б� / �����֤(unchanged)

## ��846: WASAPI ���Ŷ�ʵ�� + main ����(���)
- [x] wasapi_render.h/.cpp �º�� + AudioSink ���� + ����,Linux no-op
- [x] ���� 5/28(TDD ��->��: mix_bytes_ ���� blob �޸� Open; ���� bits �ж��� -> clean-first ��)
- [x] C0 ˫�� 0e0w; Ӱ���� rdpsnd_client 32/168 + connection_dialog 44/286
- [x] main.cpp WASAPI->waveOut->silence ������
- ����: �����Ƶ˫����֤ / ��16bit����ת�� / P2 WASAPI ���,��������

## ��847: WASAPI render ����ȥ���޸�(���)
- [x] Device::Submit ��ί�� SinkQueue(������->��->����), ������д���ֽ� bug
- [x] C0 ˫�� 0e0w; wasapi_render 6/29; Ӱ����ȫ��
- ����: �����Ƶ˫�� / ��16bit����(unchanged)

## ��848: WASAPI render ���űջ���ȫ(���)
- [x] ConvertPcmToEngineFormat ���߼�(16bit->PCM/float) + 3 ���Ա����->��
- [x] ProbeFormat SubFormat(float�ж�) + Start + PlaybackThread worker(GetBuffer/ReleaseBuffer)
- [x] C0 ˫�� 0e0w;wasapi_render 8/33;Ӱ����ȫ��
- δ��֤: ��ʵ��������(���������); ����: �����Ƶ˫�� / rdpsnd ��16bit input

## ��849: ����д����֤�ݻ�(���)
- [x] played_bytes() �ӿ� + WriteOne �ۼ� + ���Զ��� >0(��Ϊ��֤��)
- [x] ����ɾ�ۼ�->��->�ָ�->�� 8/34; C0 ˫�� 0e0w; Ӱ����ȫ��
- δ��֤: ��������(���); ����: ������� / ��16bit input

## ��850: ��Ƶ·��̽�� + WASAPI ��������(���)
- [x] ��16bit ����ȷ��(server fail-closed + ��ʽ���� self-consistent, ��ȱ��)
- [x] main ���˵�������������ȷ; ���� audio_prefers �����->�� 45/292
- [x] C0 ˫�� 0e0w; Ӱ���� rtsc_gui + rdpsnd_client 32/168
- ����: ����������� / GUI ȱ���ھ�

## ��851: DPI �������鶨λ + ��֤���(��ʵ��)
- [x] ����: ���̸�֪����������������δ����(>96DPI �������ſؼ�������=�ֳ�)
- [x] ���� layout_must_scale_for_dpi ��֤(2 ���� FAIL ȷ��ȱʵ��)
- [ ] ��852: scale_ + Scale() + 91 ������Ǩ�� + WM_DPICHANGED + �����->��

## ��852: �Ի��� DPI ����������ʵ��(���)
- [x] scale_/Sx/ScaleBox + edit/CreateButton/Resize/UpdateTab/Paint GDI ӳ������
- [x] ������->��->����(ɾ ScaleBox->��)->�ָ��� 46/294; C0 ˫�� 0e0w; Ӱ���� ui 116/624+mstsc_args 32/235
- [x] ��851 ����պ�
- ����: ����� DPI Ŀ�� / ������� / GUI ����ȱ��

## ��853: WM_DPICHANGED + CreateControls �ؽ���й©(���)
- [x] Handle() �� WM_DPICHANGED(scale_ ����+�ؽ�+��λ) + CreateControls ���پɿؼ�
- [x] ���� handles_dpi_change ��->��->����(ɾ Destroy->��)->�ָ��� 47/298; C0 ˫�� 0e0w; Ӱ���� ui 116/624+mstsc_args 32/235
- ����: ����� DPI ����Ŀ�� / ������� / GUI ����ȱ��

## ��854: GUI ����̽��(����ȱ��) + �ۺ�ð��(���)
- [x] 5 ����̽��ȫ��ȱ��; 6 �׼�+gui --help ȫ�̻ع�բ
- [x] ��̽�鷽��� discover ����ɨ
- ����: ����� DPI ����/���� / �� GUI ����

## ��855: connection_info �۵��ṹ����(���)
- [x] ���� toggle_repositions_buttons ��?->��(��ʼ������)->���� button_y �̶���->�ָ��� 48/302
- [x] C0 ˫�� 0e0w; Ӱ����ȫ��
- ����: �����֤ / �� GUI ����

## ��856: �����˱ܴ��ڱ��ⷴ��(���)
- [x] �ȴ��� SetTitle(kConnecting) + ��������ƥ��(��ȫ�ļ�����)
- [x] ����ɾ SetTitle ��->�ָ��� 49/307; C0 ˫�� 0e0w; Ӱ����ȫ��
- ����: �����֤ / �� GUI ����

## ��857: ȫ���ع�բ(���)
- [x] ctest 114/114 100% Passed; Release 0err0warn; gui --help ����
- ����: �����֤��

## ��858: ���̵�������(���)
- [x] ���� enter_confirms ��?->��(��ʵ��)->����ɾ RETURN ��->�ָ��� 50/313
- [x] C0 ˫�� 0e0w; Ӱ���� rtsc_gui
- ����: �����֤ / �·���

## ��859: DPI �����������(���)
- [x] WM_DPICHANGED �ؽ�ǰ CollectFromControls ���� UI -> �����϶���������
- [x] ���� dpi_case �� stash<recreate ����ɾ->��->�ָ��� 50/316; C0 ˫�� 0e0w
- ����: �������Ŀ�� / ���� / �·���

## ��860: main/render �߼��������(���)
- [x] HideLocalCursor/ScaleForDpi/UnscaleForDpi/ViewState/WindowTitleText ȫ�Ѹ���, ����ȱ��
- [x] ����ɨ�嵥����
- ����: �����֤�� / �˵�/���̷���̽��

## ��861: �˵����ű�����ʵ�� zoom ����(���)
- [x] ZoomMenuText(double,bool) ������ + window_win32 �����õ�һ�»�
- [x] ���� zoom_menu_text_matches_windows_title; ����̶�100%->��4 -> �ָ��� 72/7607; C0 ˫�� 0e0w; rtsc_gui 0e0w; host_cli 6/6(env)
- ����: �����֤�� / �·���

## ��862: ������խ����ť���(���)
- [x] ButtonRectFor խ��ǯ�� + ConnectionBar 7 ���߼�����
- [x] ����ɾǯ��->��2->�ָ��� 122/669; C0 ˫�� 0e0w; zoom_menu refactor ����
- ����: �����֤ / �·���

## ��863: cli_args ��ȡ(���)
- [x] 6 ��������ȡ+ί��+ph���� 6/54+����ջ�
- [x] C0 ˫�� 0e0w; rtsc_gui Դ�� cli_args.cpp
- ����: �����֤ / G2 UsbSpecAllows / G4 DpiScaledBarConfig

## ��864: usb_spec ��ȡ(���)
- [x] fail-closed �������������� 5/31 + ����ջ�
- [x] C0 ˫�� 0e0w + Ӱ���� 3 target 0e0w
- ����: G4 DpiScaledBarConfig / �����֤

## ��865: DpiScaledBarConfig(���)
- [x] �Ƴ����� ns + ͷ���� + 15 checks ֱ������ + ����ջ�
- [x] C0 ˫�� + Ӱ���� 0e0w
- ����: ����� DPI Ŀ�� / G5 graphics �������κ��� / �·���

## ��866: graphics ���κ���(���)
- [x] ���������� detail + seam ͷ + 8 checks ���� + ����ջ�(��3)
- [x] C0 ˫�� + Ӱ���� 3 target 0e0w
- ����: ����� DPI/����Ŀ��; �·���

## ��867: ȫ���ع�(���)
- [x] ȫ������ 0err0warn; ctest 116/116 100%��
- ����: ����� DPI ����Ŀ�� / �������� / GUI ��ȱ�ݷ���

## ��868: ��������(���)
- [x] �ֽڼ��޸�˫�ر��� + ��������ֵ���� + ����ջ�
- [x] C0 ˫�� + Ӱ���� 0e0w
- ����: ��� #1 ��Դ��̬(��) / #5 TLS ȡ����Ч / #7 .rdp ���涪�ֶ� / #3 #8

## ��869: ��Դ��̬(���)
- [x] �������� 1/2 + 2 ���� + ����ջ� + C0 ˫�� + Ӱ����
- ����: ��� #5 TLS ȡ����Ч(��,��ȫ) / #3 #7 #8

## ��870: TLS ȡ����ѡ(���)
- [x] ���� OR �ϲ���ֱ�Ӳ��� + ���� + ����ջ�
- [x] C0 ˫�� + Ӱ���� 0e0w
- ����: ��� #3 #6 #7 #8

## ��871: ���������(���)
- [x] EN_CHANGE -> SyncEditedField + ResizeToTab + ����(��ȷƥ��) + ����ջ�
- [x] C0 ˫�� + Ӱ���� 0e0w
- ����: ��� #6 #7 #8

## ��872: ���߳ߴ�(���)
- [x] �ɶ�У�� + ���� + ����ջ� + C0 ˫�� + Ӱ����
- ����: ��� #6 �������� / #7 .rdp ���ֶ� / #4 ���̽���(�轻����֤)

## ��873: ��������(���)
- [x] success ��֧�ָ� live ���� + �������� + ����ջ� + C0 ˫��
- ����: ��� #7(.rdp ���ֶ�) / #6b(�ؽ�ʧ������ʾ) / #4(����)

## ��874: ����ʧ����ʾ(���)
- [x] ����ʧ�ܳ��ڼ� MessageBox + �������� + ������������ê�� + ����ջ�
- ����: ��� #7(.rdp ���涪�ֶ�) / #4(���̽���,�轻��)

## ��875: ����ʵʱ��ͼ״̬(���)
- [x] fit/fullscreen ��ʵʱ + ���� + ����ջ� + C0 ˫��
- ����: #7b bpp ����(����չ BuildSessionRdpFile API) / #7c tls-insecure / #4 ���̽���

## ��876: bpp ����(���)
- [x] RdpFileSettings/����/д��/BuildSessionRdpFile/main ���� + �������� + ����ջ�
- [x] C0 ˫�� + Ӱ���� 0e0w
- ����: #7c tls-insecure ���� / #4 ���̽���

## ��877: �ع��޸�+ȫ����֤(���)
- [x] test_ui �̶���������������ê��; ȫ�� 116/116 100% passed; ���� 0e0w
- ����: ��� #7c tls-insecure ���� / #4 ���̽���(�轻��) / �·���
