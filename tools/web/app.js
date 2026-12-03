/* SICH web panel (P4 / S3): STATUS, CHAT, ORLYK, ALL MESSAGES, MAP, NAVIGATION, NODES, LORA MONITOR, RADIO, DEVICE, DIAGNOSTICS, FILES, UPDATE. Served by the device itself, works offline. */
'use strict';
(function () {
  var $ = function (s, r) { return (r || document).querySelector(s); };
  var esc = function (s) { return String(s == null ? '' : s).replace(/[&<>"']/g, function (c) { return { '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]; }); };

  // ------------------------------------------------------------------ words
  var T = {
    en: {
      panel: '{dev} · web panel', pw: 'Password', login: 'Log in', checking: 'Checking…',
      codeOnly: 'This device has no fixed password: every login takes a new one-time code from its screen.', codeL: 'Code from the device screen', codeWhere: 'When a phone or PC joins, the device shows a 6-digit code on its screen for 2 minutes. It works once.',
      usePw: 'use the password instead', useCode: 'use a code from the device screen', wrongCode: 'Wrong or old code: look at the device screen again.', codeNew: 'The code has changed: type the new one from the device screen.',
      pwWhere: 'The password is on the device: SETTINGS › WEB PANEL. It never travels over the air: the browser proves it knows it.',
      wrong: 'Wrong password.', locked: 'Too many wrong tries. Login opens again in ', expired: 'The challenge expired. Try again.',
      noLink: 'The device does not answer. Is your phone still on its Wi-Fi?', loggedOut: 'You were logged out.', pwChanged: 'Password changed. Log in with the new one.',
      logout: 'Log out', live: 'LIVE', offline: 'NO LINK',
      status: 'STATUS', device: 'DEVICE',
      statusSub: 'what the device is doing now', deviceSub: 'changes apply at once, as on the screen',
      up: 'uptime', fw: 'firmware', pnl: 'panel', sn: 'S/N',
      lora: 'LORA', ew: 'EW', gps: 'GPS', net: 'NETWORK', sd: 'STORAGE', sys: 'SYSTEM',
      on: 'ON', off: 'OFF', fail: 'FAIL', none: 'NONE', ok: 'OK', paused: 'PAUSED',
      freq: 'frequency', preset: 'profile', sf: 'spreading', bw: 'bandwidth', tx: 'power', relay: 'repeater',
      air: 'airtime this hour', heard: 'nodes heard (15 min)', known: 'nodes known', unread: 'unread messages',
      own: 'own channel', band433: 'whole band', noise: 'noise', base: 'quiet level', peak: 'peak', busy: 'busy',
      thr: 'jam line', learning: 'learning', noData: 'no data', noModule: 'no module', loraOff: 'LoRa off',
      fix: 'FIX', search: 'SEARCHING', sats: 'satellites', pos: 'position', alt: 'altitude', speed: 'speed', lastFix: 'last fix', time: 'clock', tz: 'zone',
      gpsTime: 'from GPS', noTime: 'not set',
      hotspot: 'hotspot', joined: 'joined', home: 'home Wi-Fi', ip: 'address', name: 'name', notConn: 'not connected', staOff: 'off',
      card: 'SD card', used: 'used', noCard: 'no card', panelEnc: 'panel on the card', encrypted: 'encrypted to this device',
      heap: 'free RAM', psram: 'PSRAM free', key: 'device key', ready: 'ready', missing: 'missing', viewers: 'live panels',
      sosOn: 'OUR SOS IS ON', sosHeard: 'SOS HEARD', sosHeardTxt: 'open SOS on the device to answer', sent: 'sent', answered: 'answered',
      jam: 'JAMMING', jamTxt: 'messages may not get through', suspect: 'SUSPICIOUS NOISE',
      test: ['LORA 868', 'LORA 433', 'GPS', 'SD CARD', 'DEVICE KEY', 'HOME WI-FI'],
      // device page
      sIdent: 'IDENTITY', sScreen: 'SCREEN', sSound: 'SOUND', sVoice: 'VOICE', sPlace: 'LOCATION AND TIME', sAlerts: 'ALERTS', sNet: 'NETWORK', sSec: 'SECURITY', sMaint: 'MAINTENANCE',
      nodeName: 'Node name', nodeNameH: 'Others see it in their node list. Empty = ', save: 'Save', saved: 'Saved',
      sharePos: 'Share position', sharePosH: 'Your GPS position goes out with the node info every 15 min.',
      devLang: 'Screen language', devLangH: 'Language of the device itself.',
      bright: 'Brightness', scrOff: 'Screen timeout', scrOffH: 'Dims when nobody touches it.', never: 'never',
      shade: 'Message shade', shadeH: 'How long a new message stays on top.',
      sounds: 'Sounds', soundsH: 'Clicks and tones. An SOS siren always sounds.', vol: 'Volume',
      vLen: 'Voice message length', vQ: 'Voice quality', vQH: 'Higher = clearer, but longer on air.', autoplay: 'Play incoming voice', roger: 'Roger tone', rogerH: 'Short tone at the end of a voice message.',
      mic: 'Microphone', low: 'low', mid: 'mid', high: 'high',
      gpsOn: 'GPS receiver', utc: 'Time zone', utcH: 'UTC offset for the clock.', zoneH: 'Kyiv, London and Warsaw / Berlin change to summer time and back by themselves; a fixed UTC offset never does.', summerNow: 'summer time now',
      ewAl: 'Jamming alerts', ewAlH: 'Shade and sound when a band becomes JAMMING.',
      homeWifi: 'Home Wi-Fi', homeWifiH: 'Lets you open the panel from your own network.', radioNote: 'Scanning or connecting can drop this page for a few seconds (the hotspot moves to the home network channel).', scan: 'Scan', scanning: 'Scanning…', forget: 'Forget',
      wifiPw: 'Wi-Fi password', connect: 'Connect', connecting: 'Connecting…', open: 'open',
      hotspotT: 'Hotspot', hotspotH: 'The device’s own Wi-Fi. Off = only through your home network.',
      chPw: 'Change password', curPw: 'Current password', newPw: 'New password', newPw2: 'New password again', pwRule: 'At least 8 characters.',
      pwMismatch: 'The new passwords differ.', pwShort: 'The new password is too short.', changing: 'Changing…', change: 'Change',
      restart: 'Restart device', restartH: 'The panel comes back in about 20 s.', again: 'Tap again to restart', restarting: 'Restarting…',
      radio: 'RADIO', radioSub: 'LoRa 868 link: new settings run on trial for 60 s',
      loraOn: 'LoRa radio', loraOnH: 'Off = no mesh at all (the EW 868 monitor stops too).', prof: 'PROFILE', profH: 'Protocol + preset. Every node of one mesh must use the same profile, frequency, SF, bandwidth and coding rate.',
      link: 'LINK', freqL: 'Frequency', freqH: 'E22-900M30S: 850-930 MHz.', bwL: 'Bandwidth', sfL: 'Spreading factor', sfH: 'Higher = farther and harder to jam, but longer on air.',
      crL: 'Coding rate', crH: 'More = survives more noise, a bit longer on air.', pwL: 'Transmit power', pwH: 'At the antenna (SX1262 + the module amplifier).',
      relayL: 'Repeater', relayH: 'Re-send others\u2019 packets (Meshtastic profile only).',
      est: 'WHAT IT MEANS', estH: 'Estimates from the LoRa formulas (open terrain, antennas not counted).', now: 'now', neu: 'new',
      airMsg: 'one message on air', sens: 'receiver sensitivity', budget: 'link budget', perHour: 'messages per hour (duty cycle)', range: 'range vs now',
      legal: 'EU / UK licence-free limit here: ', legalOut: 'Outside the EU / UK 868 band: check your licence.', legalCross: 'The channel crosses a sub-band edge: the strictest limit applies (0.1 % air time).', erpNote: 'ERP = power at the connector + antenna gain (dBi) - 2.15 dB.', changedElse: 'Settings were changed on the device: the form shows your edits, the NOW column is fresh.', duty: 'duty cycle',
      apply: 'Apply for 60 s', save: 'Save', discard: 'Discard', noChange: 'No changes.', trial: 'NEW SETTINGS ON TRIAL',
      trialH: 'They switch back by themselves unless you keep them.', keep: 'Keep', revert: 'Revert now', heardSince: 'nodes heard', pktSince: 'packets',
      kept: 'Kept.', revertedMsg: 'Old settings are back: ', offSaved: 'LoRa is off: saved, they apply when it is on.', pausedNote: 'EW 868 sweep is running: the mesh is paused.',
      bk: 'Save settings to a file', bkH: 'Radio, screen, sound, node name. No passwords.', bkBtn: 'Download',
      rs: 'Load settings from a file', rsH: 'A file saved here before (after a reflash, or to copy to another SICH-{dev}).', rsBtn: 'Choose file',
      rsOk: 'Settings loaded.', rsName: 'The node name was kept: the file is from another device.', rsBad: 'This is not a settings file.', rsRadio: 'The radio did not start with the file\u2019s link settings: the previous ones are kept.',
      chat: 'CHAT', nodes: 'NODES', nodesSub: 'everyone the radio has heard', chatsL: 'conversations', newChat: '+ New', noChats: 'No messages yet. Start one with + New.',
      you: 'you', voiceMsg: 'voice', pickChat: 'Pick a conversation or start a new one.', allSub: 'everyone in range', heard: 'heard', agoW: 'ago', notHeard: 'not heard yet',
      back: 'Back', nodeCard: 'Node', older: 'Older messages', noMsgs: 'No messages here yet.', typeMsg: 'Message', send: 'Send',
      openName: 'OPEN \u00b7 not protected', openSub: 'receive only', netMade: 'created here', netJoined: 'joined', delChat: 'Delete chat', clearHist: 'Clear history', delAgain: 'Tap again to delete',
      st0: 'queued (waits for the radio / airtime)', st1: 'sending', st2: 'on air', st3: 'delivered', st4: 'not delivered', st5: '',
      playDev: 'Play on the device speaker', playing: 'Playing on the device', copy: 'Copy', copied: 'Copied:', pickH: 'Who do you want to write to?', noNodes: 'No nodes heard yet.',
      nq: 'Search by name or id', in15: 'heard in 15 min', noMatch: 'Nothing matches.', nameCol: 'Node', heardCol: 'Heard', sigCol: 'Signal', hopsCol: 'Hops', distCol: 'Distance', battCol: 'Battery',
      noPos: 'no position', noOwnPos: 'no own fix', fewPkts: 'Not enough packets for a graph yet.', now2: 'now', sigHist: 'SIGNAL', posAge: 'position from',
      direct: 'direct', message: 'Message', ping: 'Ping', pinging: 'Ping sent, waiting for the answer\u2026', rtt: 'round trip', back2: 'answer heard', there: 'it heard us', noAnswer: 'No answer in time.', notSent: 'Not sent: LoRa off or the airtime budget is used up.',
      map: 'MAP', tPoint: 'Point', tMeasure: 'Measure', tProfile: 'Radio path', me: 'Me', phosphor: 'Phosphor', original: 'Original',
      h_point: 'Tap the map to pick a point.', h_measure: 'Tap points to measure a route.', h_profile: 'Tap point A, then point B.', h_profileB: 'Tap point B (or a node).',
      oldBrowser: 'This browser cannot unpack the map tiles: use a current Chrome, Edge, Firefox or Safari 16.4+.', noMapT: 'No map on the SD card.', noMapH: 'Copy a .smap file to the card: nodes and points are shown on a blank grid until then.', noFix: 'No GPS position yet.',
      cancelled: 'cancelled', lastFix: 'last fix', picked: 'Picked point', fromYou: 'From you:', sendTo: 'Send to', sendPt: 'Send point', ptSent: 'Point sent to the chat.', profTo: 'Radio path',
      total: 'total', undo: 'Undo', clear: 'Clear', close: 'Close', antA: 'antenna A', antB: 'antenna B', clearance: 'worst clearance', fspl: 'free-space loss', diffr: 'terrain loss (knife edge)',
      margin: 'link margin', free: 'free', aboveLos: 'of terrain above the line', vClear: 'LINE OF SIGHT CLEAR · 60% Fresnel free', vPart: 'FRESNEL ZONE PARTLY BLOCKED', vBlock: 'TERRAIN BLOCKS THE LINE OF SIGHT',
      oGood: 'link likely', oMarg: 'marginal', oBad: 'unlikely', noElev: 'No elevation data for this path in the map file.',
      profNote: 'Terrain only (Copernicus DEM, 4/3 earth). Buildings, trees and the antennas\u2019 gain are not counted.', profHoles: 'Part of the path is outside the map: filled from the nearest known height.',
      panelLang: 'Panel language', fail2: 'Failed: ', mapView: 'Map view', v3db: '3D + buildings', noWebGL: 'This browser has no WebGL: the map cannot be drawn. Use a current Chrome, Edge, Firefox or Safari.', noDem: 'This map file has no elevation data: 3D is not possible.', noBld: 'This map file has no buildings yet: export it again in sich-map to get them.',
      files: 'FILES', filesSub: 'the SD card: maps, tracks, chat history', update: 'UPDATE', updateSub: 'firmware and web panel, with automatic rollback', device_s: 'DEVICE', update_s: 'UPDATE',
      nav: 'NAVIGATION', nav_s: 'NAV', navSub: 'compass, own position and the radar of nodes', cmp: 'COMPASS', hdg: 'heading', chipL: 'chip',
      calOk: 'calibrated', calNo: 'not calibrated', calWait: 'turn the device to calibrate', calHow: 'Turn the device slowly through a full circle, held flat, away from metal.', calBtn: 'Calibrate again', calDone: 'Calibration started: turn the device a full circle.',
      noCmp: 'No compass answers on the I2C bus.', cmpRetry: 'Look again', hsLog: 'HOTSPOT LOG', hsH: 'What each phone did while joining the hotspot: why the sign-in window did or did not open. Newest at the top.', hsNone: 'Nothing yet: join the hotspot with a phone.', hsClear: 'Clear', skyL: 'SATELLITES', skyH: 'signal in dB-Hz; bright = used in the fix', skyNone: 'No satellites in view yet.', inFix: 'in the fix', heard: 'heard', inView: 'in view', loc: 'LOCATION', share: 'sharing position', sendPos: 'Send my position now', posSent: 'Position sent to the mesh.', onMap: 'Show on the map',
      radar: 'RADAR', rng: 'range', auto: 'auto', noRadarPos: 'No own position yet: the radar needs a GPS fix (or the last one saved).', noRadarNodes: 'No node has sent its position yet.', outside: 'outside the range', northUp: 'north up',
      monitor: 'LORA MONITOR', monitor_s: 'MON.', monitorSub: 'every packet the radio hears, newest first', rxL: 'packets received', crcL: 'CRC errors', pause: 'Pause', resume: 'Resume',
      ageCol: 'heard', fromCol: 'from', toCol: 'to', typeCol: 'type', lenCol: 'bytes', allL: 'all', crcBad: 'bad CRC', toRadio: 'Radio settings',
      noPkts: 'No packets heard yet. Another SICH or Meshtastic node on the same profile shows up here.', radioOffH: 'LoRa is turned off.', radioFailH: 'The radio did not start: ',
      orlyk: 'ORLYK', orlContacts: 'contacts', orlInvite: '+ Invite', orlJoin: '+ Add by code', orlSettings: 'Settings', orlContact: 'Contact',
      orlNoContacts: 'No contacts yet. Invite someone or add their code.', orlCheck: 'compare the safety number', orlIsOn: 'on', orlIsOff: 'off', orlEvery: 'every',
      orlOff: 'switched off', orlNoWifi: 'no Wi-Fi or phone', orlNoStore: 'no card to keep the keys', orlConnecting: 'connecting', orlOnline: 'online', orlOnlinePhone: 'online via phone', orlError: 'server error',
      orlNoMem: 'did not start', orlNoMemL: 'ORLYK did not start on the device: not enough memory.',
      orlInviteH: 'Invite', orlValid: 'valid', orlTellCode: 'Tell them this code (or let them scan the QR):', orlTheyDo: 'They open ORLYK > + Add by code on their device or panel. The code works once, for 10 minutes.',
      orlWaitThem: 'waiting for the other device…', orlWaitJoin: 'connecting to them…', orlFinishing: 'they answered: finishing…', orlWaitWifi: 'no internet: Wi-Fi or the SICH Mesh app on a phone',
      orlNobody: 'Nobody came', orlCodeGone: 'The code is no longer valid.', orlNewCode: 'New code',
      orlJoinH: 'Add by code', orlJoinSub: 'the code from their screen', orlTheirCode: 'Their 12-character code', orlConnect: 'Connect', orlCodeSent: 'The code went out',
      orlJoinNote: 'Letters and digits; dashes, spaces and lower case are fine.', orlNoAnswer: 'No answer: check the code (it works once, for 10 minutes).',
      orlPace: 'Rhythm', orlPaceNote: 'One exchange with the server this often, whether there is a message or not: nobody can tell when you write. 5 s answers fastest, 30 s saves battery.',
      orlServer: 'Server', orlServerNote: 'The server only passes sealed frames of the same size and keeps them 60 seconds; it never sees names, texts or who talks to whom. Anyone can run their own (sich-relay).',
      orlAbout: 'An anonymous chat over the internet: from anywhere to anywhere, as long as the device has Wi-Fi.', orlAbout2: 'Encrypted end to end on the devices (Noise + Double Ratchet); the server keeps nothing. Start with + Invite or + Add by code.',
      orlTurnOn: 'Turn ORLYK on', orlSafety: 'Safety number', orlSameQ: 'The same numbers on both screens?', orlSameHow: 'Compare face to face or by a call. Different numbers mean someone is in the middle.',
      orlName: 'Name for this contact', orlNameP: 'a name only you see', orlSame: '✓ The same', orlSave: '✓ Save', orlDiff: '✕ Different', orlDiffNote: 'Different deletes the contact (press twice).',
      orlChecked: 'Checked earlier.', orlToChat: '◀ Conversation', orlDelAgain: 'Again = delete', orlDeleted: 'Contact deleted', orlDelete: 'Delete', orlNameLong: 'The name is too long (23 bytes).',
      orlE2E: 'end-to-end encrypted', orlNoMsgs: 'No messages yet. The server keeps nothing: texts live only on the two devices.',
      orlSt0: 'queued: waiting for the server', orlSt1: 'sent', orlSt2: 'delivered', orlSt3: 'not delivered in 24 h',
      feed: 'ALL MESSAGES', feed_s: 'ALL', feedSub: 'one feed of every text the radio heard, newest first', noFeed: 'Nothing received yet: every text from the mesh shows up here.', reply: 'Reply', msgsL: 'messages',
      diag: 'DIAGNOSTICS', diag_s: 'DIAG.', diagSub: 'components, memory and why the device last restarted', parts: 'COMPONENTS', i2cL: 'I2C bus', i2cNone: 'nothing answers', lastR: 'LAST RESTART', normal: 'normal start',
      dumpL: 'crash dump', dumpH: 'Send this to the developer: the addresses point at the exact place in the firmware.', mem: 'MEMORY', heapMin: 'lowest free RAM', block: 'largest internal block', cpu: 'processor',
      p_mcu: 'Processor', p_display: 'Display', p_lora868: 'LoRa 868', p_lora433: 'LoRa 433', p_gps: 'GPS', p_compass: 'Compass', p_knob: 'Knob', p_keyboard: 'Keyboard', p_audio: 'Audio', p_sd: 'microSD',
      s_ok: 'OK', s_missing: 'not found', s_onair: 'on air', s_off: 'off', s_found: 'found', s_calibrated: 'calibrated', s_fail: 'fail',
      noCardH: 'Put a microSD card in the device: maps, tracks and the chat history live there.', freeL: 'free', maps: 'MAPS', tracks: 'TRACKS',
      encT: 'ENCRYPTION', encH: 'Chat history, tracks and the panel are encrypted to this device. A card taken out shows nothing readable; downloads here give plain files.', noKeyH: 'The device key is missing: the history is kept in memory only.',
      relief: 'relief', activeMap: 'IN USE', badMap: 'DAMAGED', useMap: 'Use', del: 'Delete', delAgain: 'Tap again', noMaps: 'No maps on the card yet.',
      upMap: 'Add a map', upMapH: 'A .smap file made with sich-map. It goes to /maps and becomes the map in use.', chooseSmap: 'Choose .smap',
      sealed: 'encrypted', sealing: 'being encrypted', dlGpx: 'GPX', noTracks: 'No tracks yet. Record one on the device: DEVELOPER › SITE SURVEY.',
      chatHist: 'CHAT HISTORY', msgsN: '%1 messages in %2 conversations', chatSealed: 'encrypted on the card', chatEmpty: 'nothing saved yet', export: 'Export .txt',
      foreignT: 'History of another device key', foreignH: 'Saved before a full flash erase: it cannot be opened any more.',
      diagT: 'DIAGNOSTICS', diagL: 'Diagnostic report', diagH: 'Versions, radio, memory, card. No passwords, no position: safe to send for support.',
      uploading: 'Uploading', cancel: 'Cancel', mapUsed: 'Map switched.', busyUp: 'An upload is already running.', badName: 'Rename the file: letters, digits, . _ - and .smap at the end.',
      noSpace: 'Not enough free space on the card', notSmap: 'This is not a SICH map file (.smap from sich-map).', finishing: 'Checking the map…', mapUploaded: 'Map uploaded and in use.', upBroke: 'The upload broke off.', noClock: 'no clock',
      fwE1: 'This is not a SICH firmware file (.sfw).', fwE2: 'The signature is not valid: only official SICH firmware is accepted.', fwE3: 'This firmware is for another board revision.', fwE4: 'Wrong file size.',
      fwE5: 'The file is incomplete.', fwE6: 'The image does not fit this chip.', fwE7: 'Another update is running.', fwE8: 'Flash write failed. Nothing changed: the current firmware stays.',
      fwE9: 'The file is damaged (hash). Nothing changed.', fwE10: 'The image did not pass the check. Nothing changed.', fwE11: 'This firmware is already running.',
      fwNote: 'LAST EVENT', checking: 'CHECKING', confirmed: 'CONFIRMED', unknownBuild: 'unknown build', broken: 'did not start', none2: 'none',
      firmware: 'FIRMWARE', version: 'version', built: 'built', board: 'board', buildId: 'build', prevFw: 'previous', rollback: 'Go back to',
      rollAgain: 'Tap again to restart into it', rollBack: 'Starting the previous firmware.',
      webPanel: 'WEB PANEL', panelH: 'Kept on the SD card (encrypted) and in the device memory. A newer sich-web.pkg replaces it; an older one is refused.', choosePkg: 'Choose .pkg', pkgOk: 'Panel %1 installed. Reloading…',
      fwUp: 'INSTALL FIRMWARE', fwH: 'A .sfw file of a SICH-{dev} release. It is checked before anything is written.', chooseSfw: 'Choose .sfw',
      file: 'file', size: 'size', install: 'Install and restart', fwKeeps: 'Settings, chat history, maps and the device key stay.',
      fwOtherRev: 'This file is for %1 boards; this device needs %2.', fwOlder: 'This is an older version than the one running.', fwSame: 'This is the version that runs now.',
      fwSos: 'An SOS is on: update after it is cancelled.', fwWait: 'The firmware that runs now is still being checked: install in %1 s.', tooBig: 'Maps of 2 GB and more are not supported: export a smaller area in sich-map.', fwSending: 'Sending and writing', fwVerify: 'Checking the image…', fwDont: 'Keep this page open and the device on.',
      fwOk: 'Firmware verified.', fwReady: 'Firmware %1 is written. It starts after a restart.', restartNow: 'Restart now', fwBack: 'The panel comes back in about 30 s: log in again to see the result.', noBack: 'The device did not come back in 2 min. Check its screen.',
      safetyT: 'HOW IT STAYS SAFE', safe1: 'Only firmware signed by SICH is accepted; the file is checked twice (signature, then the whole image).',
      safe2: 'It is written next to the running one: an unplugged cable or a broken upload changes nothing.',
      safe3: 'The new firmware runs on probation for 30 s. If it hangs or restarts, the device goes back to the previous one by itself.',
      safe4: 'Rev 1.x and rev 3.x boards need different files: the panel says which one this device takes.',
      safe4one: 'One file fits every SICH-{dev} board.'
    },
    uk: {
      panel: '{dev} · вебпанель', pw: 'Пароль', login: 'Увійти', checking: 'Перевіряю…',
      codeOnly: 'На цьому пристрої немає постійного пароля: кожен вхід потребує нового одноразового коду з його екрана.', codeL: 'Код з екрана пристрою', codeWhere: 'Коли телефон чи ПК підключається, пристрій показує на екрані 6-значний код на 2 хвилини. Він спрацьовує один раз.',
      usePw: 'увійти паролем', useCode: 'увійти кодом з екрана', wrongCode: 'Невірний або старий код: подивіться на екран пристрою ще раз.', codeNew: 'Код змінився: введіть новий з екрана пристрою.',
      pwWhere: 'Пароль є на пристрої: НАЛАШТУВАННЯ › ВЕБПАНЕЛЬ. Він не передається мережею: браузер лише доводить, що знає його.',
      wrong: 'Невірний пароль.', locked: 'Забагато невірних спроб. Вхід відкриється через ', expired: 'Запит застарів. Спробуйте ще раз.',
      noLink: 'Пристрій не відповідає. Телефон ще підключений до його Wi-Fi?', loggedOut: 'Сеанс завершено.', pwChanged: 'Пароль змінено. Увійдіть з новим.',
      logout: 'Вийти', live: 'НАЖИВО', offline: 'НЕМАЄ ЗВ’ЯЗКУ',
      status: 'СТАН', device: 'ПРИСТРІЙ',
      statusSub: 'що пристрій робить зараз', deviceSub: 'зміни діють одразу, як на екрані',
      up: 'працює', fw: 'прошивка', pnl: 'панель', sn: 'S/N',
      lora: 'LORA', ew: 'РЕБ', gps: 'GPS', net: 'МЕРЕЖА', sd: 'ПАМ’ЯТЬ', sys: 'СИСТЕМА',
      on: 'УВІМК', off: 'ВИМК', fail: 'ЗБІЙ', none: 'НЕМАЄ', ok: 'OK', paused: 'ПАУЗА',
      freq: 'частота', preset: 'профіль', sf: 'SF', bw: 'смуга', tx: 'потужність', relay: 'ретранслятор',
      air: 'ефір за годину', heard: 'чути вузлів (15 хв)', known: 'відомо вузлів', unread: 'непрочитаних',
      own: 'свій канал', band433: 'весь діапазон', noise: 'шум', base: 'тихий рівень', peak: 'пік', busy: 'зайнято',
      thr: 'межа глушіння', learning: 'вчиться', noData: 'немає даних', noModule: 'немає модуля', loraOff: 'LoRa вимк',
      fix: 'ФІКС', search: 'ПОШУК', sats: 'супутників', pos: 'позиція', alt: 'висота', speed: 'швидкість', lastFix: 'остання позиція', time: 'годинник', tz: 'пояс',
      gpsTime: 'з GPS', noTime: 'не встановлено',
      hotspot: 'точка доступу', joined: 'підключено', home: 'домашній Wi-Fi', ip: 'адреса', name: 'назва', notConn: 'не підключено', staOff: 'вимк',
      card: 'SD-карта', used: 'зайнято', noCard: 'немає карти', panelEnc: 'панель на карті', encrypted: 'зашифрована під цей пристрій',
      heap: 'вільна RAM', psram: 'вільна PSRAM', key: 'ключ пристрою', ready: 'готовий', missing: 'немає', viewers: 'відкритих панелей',
      sosOn: 'НАШ SOS УВІМКНЕНО', sosHeard: 'ЧУТИ SOS', sosHeardTxt: 'відкрийте SOS на пристрої, щоб відповісти', sent: 'надіслано', answered: 'відповіли',
      jam: 'ГЛУШІННЯ', jamTxt: 'повідомлення можуть не пройти', suspect: 'ПІДОЗРІЛИЙ ШУМ',
      test: ['LORA 868', 'LORA 433', 'GPS', 'SD-КАРТА', 'КЛЮЧ', 'ДОМ. WI-FI'],
      sIdent: 'ВУЗОЛ', sScreen: 'ЕКРАН', sSound: 'ЗВУК', sVoice: 'ГОЛОС', sPlace: 'ПОЗИЦІЯ І ЧАС', sAlerts: 'ТРИВОГИ', sNet: 'МЕРЕЖА', sSec: 'БЕЗПЕКА', sMaint: 'ОБСЛУГОВУВАННЯ',
      nodeName: 'Назва вузла', nodeNameH: 'Інші бачать її у списку вузлів. Порожньо = ', save: 'Зберегти', saved: 'Збережено',
      sharePos: 'Ділитися позицією', sharePosH: 'Ваша позиція GPS іде разом з даними вузла раз на 15 хв.',
      devLang: 'Мова екрана', devLangH: 'Мова самого пристрою.',
      bright: 'Яскравість', scrOff: 'Згасання екрана', scrOffH: 'Тьмяніє без дотиків.', never: 'ніколи',
      shade: 'Шторка повідомлень', shadeH: 'Скільки нове повідомлення тримається зверху.',
      sounds: 'Звуки', soundsH: 'Клацання і сигнали. Сирена SOS звучить завжди.', vol: 'Гучність',
      vLen: 'Довжина голосового', vQ: 'Якість голосу', vQH: 'Вища = чіткіше, але довше в ефірі.', autoplay: 'Програвати вхідні', roger: 'Сигнал «прийом»', rogerH: 'Короткий тон у кінці голосового.',
      mic: 'Мікрофон', low: 'низька', mid: 'середня', high: 'висока',
      gpsOn: 'Приймач GPS', utc: 'Часовий пояс', utcH: 'Зсув від UTC для годинника.', zoneH: 'Київ, Лондон і Варшава / Берлін самі переходять на літній час і назад; сталий зсув UTC — ніколи.', summerNow: 'зараз літній час',
      ewAl: 'Тривоги глушіння', ewAlH: 'Шторка і звук, коли діапазон стає ГЛУШІННЯ.',
      homeWifi: 'Домашній Wi-Fi', homeWifiH: 'Щоб відкривати панель зі своєї мережі.', radioNote: 'Пошук чи підключення можуть на кілька секунд обірвати цю сторінку (точка переходить на канал домашньої мережі).', scan: 'Шукати', scanning: 'Шукаю…', forget: 'Забути',
      wifiPw: 'Пароль Wi-Fi', connect: 'Підключити', connecting: 'Підключаю…', open: 'відкрита',
      hotspotT: 'Точка доступу', hotspotH: 'Власний Wi-Fi пристрою. Вимк = лише через домашню мережу.',
      chPw: 'Змінити пароль', curPw: 'Поточний пароль', newPw: 'Новий пароль', newPw2: 'Новий пароль ще раз', pwRule: 'Щонайменше 8 символів.',
      pwMismatch: 'Нові паролі різні.', pwShort: 'Новий пароль закороткий.', changing: 'Змінюю…', change: 'Змінити',
      restart: 'Перезапустити пристрій', restartH: 'Панель повернеться приблизно за 20 с.', again: 'Ще раз, щоб перезапустити', restarting: 'Перезапуск…',
      radio: 'РАДІО', radioSub: 'канал LoRa 868: нові налаштування діють 60 с на пробу',
      loraOn: 'Радіо LoRa', loraOnH: 'Вимк = мережі немає зовсім (монітор РЕБ 868 теж зупиняється).', prof: 'ПРОФІЛЬ', profH: 'Протокол + набір параметрів. Усі вузли однієї мережі мають мати однакові профіль, частоту, SF, смугу і CR.',
      link: 'КАНАЛ', freqL: 'Частота', freqH: 'E22-900M30S: 850-930 МГц.', bwL: 'Смуга', sfL: 'SF (розширення спектра)', sfH: 'Більше = далі й стійкіше до глушіння, але довше в ефірі.',
      crL: 'Кодування (CR)', crH: 'Більше = переживає більше шуму, трохи довше в ефірі.', pwL: 'Потужність передачі', pwH: 'На антені (SX1262 + підсилювач модуля).',
      relayL: 'Ретранслятор', relayH: 'Пересилати чужі пакети (лише профіль Meshtastic).',
      est: 'ЩО ЦЕ ДАЄ', estH: 'Оцінки за формулами LoRa (відкрита місцевість, без підсилення антен).', now: 'зараз', neu: 'нове',
      airMsg: 'одне повідомлення в ефірі', sens: 'чутливість приймача', budget: 'енергетичний бюджет', perHour: 'повідомлень на годину (ліміт ефіру)', range: 'дальність відносно зараз',
      legal: 'Межа без ліцензії в ЄС / UK тут: ', legalOut: 'Поза діапазоном 868 ЄС / UK: перевірте свою ліцензію.', legalCross: 'Канал перетинає межу піддіапазону: діє найсуворіший ліміт (0.1 % ефіру).', erpNote: 'ERP = потужність на роз\u2019ємі + підсилення антени (dBi) - 2.15 dB.', changedElse: 'Налаштування змінили на пристрої: у формі ваші правки, колонка «зараз» оновлена.', duty: 'ліміт ефіру',
      apply: 'Застосувати на 60 с', save: 'Зберегти', discard: 'Скасувати', noChange: 'Змін немає.', trial: 'НОВІ НАЛАШТУВАННЯ НА ПРОБІ',
      trialH: 'Самі повернуться назад, якщо не залишити.', keep: 'Залишити', revert: 'Повернути зараз', heardSince: 'вузлів чути', pktSince: 'пакетів',
      kept: 'Залишено.', revertedMsg: 'Повернуто старі налаштування: ', offSaved: 'LoRa вимкнено: збережено, діятимуть після ввімкнення.', pausedNote: 'Іде сканування РЕБ 868: меш на паузі.',
      bk: 'Зберегти налаштування у файл', bkH: 'Радіо, екран, звук, назва вузла. Без паролів.', bkBtn: 'Завантажити',
      rs: 'Відновити з файлу', rsH: 'Файл, збережений тут раніше (після перепрошивки або щоб скопіювати на інший SICH-{dev}).', rsBtn: 'Обрати файл',
      rsOk: 'Налаштування відновлено.', rsName: 'Назву вузла не змінено: файл з іншого пристрою.', rsBad: 'Це не файл налаштувань.', rsRadio: 'Радіо не запустилось з параметрами з файлу: залишено попередні.',
      chat: 'ЧАТ', nodes: 'ВУЗЛИ', nodesSub: 'усі, кого чуло радіо', chatsL: 'розмови', newChat: '+ Нова', noChats: 'Повідомлень ще немає. Почніть з + Нова.',
      you: 'ви', voiceMsg: 'голос', pickChat: 'Оберіть розмову або почніть нову.', allSub: 'усі в зоні зв\u2019язку', heard: 'чули', agoW: 'тому', notHeard: 'ще не чули',
      back: 'Назад', nodeCard: 'Вузол', older: 'Старіші повідомлення', noMsgs: 'Тут ще немає повідомлень.', typeMsg: 'Повідомлення', send: 'Надіслати',
      openName: 'ВІДКРИТА \u00b7 незахищено', openSub: 'лише прийом', netMade: 'створена', netJoined: 'приєднано', delChat: 'Видалити чат', clearHist: 'Очистити історію', delAgain: 'Ще раз, щоб видалити',
      st0: 'у черзі (чекає радіо / ефіру)', st1: 'надсилається', st2: 'в ефірі', st3: 'доставлено', st4: 'не доставлено', st5: '',
      playDev: 'Програти на динаміку пристрою', playing: 'Грає на пристрої', copy: 'Копіювати', copied: 'Скопійовано:', pickH: 'Кому написати?', noNodes: 'Вузлів ще не чути.',
      nq: 'Пошук за назвою чи id', in15: 'чути за 15 хв', noMatch: 'Нічого не знайдено.', nameCol: 'Вузол', heardCol: 'Чули', sigCol: 'Сигнал', hopsCol: 'Хопи', distCol: 'Відстань', battCol: 'Батарея',
      noPos: 'без позиції', noOwnPos: 'немає своєї позиції', fewPkts: 'Ще замало пакетів для графіка.', now2: 'зараз', sigHist: 'СИГНАЛ', posAge: 'позиція від',
      direct: 'напряму', message: 'Написати', ping: 'Пінг', pinging: 'Пінг надіслано, чекаю відповідь\u2026', rtt: 'туди й назад', back2: 'відповідь чули', there: 'нас чули', noAnswer: 'Немає відповіді вчасно.', notSent: 'Не надіслано: LoRa вимкнено або вичерпано ліміт ефіру.',
      map: 'МАПА', tPoint: 'Точка', tMeasure: 'Відстань', tProfile: 'Радіотраса', me: 'Я', phosphor: 'Фосфор', original: 'Оригінал',
      h_point: 'Торкніться мапи, щоб обрати точку.', h_measure: 'Торкайтеся точок, щоб виміряти маршрут.', h_profile: 'Торкніться точки A, потім B.', h_profileB: 'Торкніться точки B (або вузла).',
      oldBrowser: 'Цей браузер не вміє розпаковувати плитки мапи: потрібен сучасний Chrome, Edge, Firefox або Safari 16.4+.', noMapT: 'На SD-карті немає мапи.', noMapH: 'Скопіюйте файл .smap на карту: доти вузли й точки показано на порожній сітці.', noFix: 'Ще немає позиції GPS.',
      cancelled: 'скасовано', lastFix: 'остання позиція', picked: 'Обрана точка', fromYou: 'Від вас:', sendTo: 'Кому', sendPt: 'Надіслати точку', ptSent: 'Точку надіслано в чат.', profTo: 'Радіотраса',
      total: 'разом', undo: 'Назад', clear: 'Очистити', close: 'Закрити', antA: 'антена A', antB: 'антена B', clearance: 'найгірший просвіт', fspl: 'втрати у вільному просторі', diffr: 'втрати на рельєфі',
      margin: 'запас лінії', free: 'вільно', aboveLos: 'рельєфу вище лінії', vClear: 'ПРЯМА ВИДИМІСТЬ · 60% ЗОНИ ФРЕНЕЛЯ ВІЛЬНІ', vPart: 'ЗОНУ ФРЕНЕЛЯ ЧАСТКОВО ЗАКРИТО', vBlock: 'РЕЛЬЄФ ЗАКРИВАЄ ПРЯМУ ВИДИМІСТЬ',
      oGood: 'зв\u2019язок імовірний', oMarg: 'на межі', oBad: 'малоймовірний', noElev: 'У файлі мапи немає висот для цієї траси.',
      profNote: 'Лише рельєф (Copernicus DEM, Земля 4/3). Будинки, дерева й підсилення антен не враховано.', profHoles: 'Частина траси поза мапою: заповнено найближчою відомою висотою.',
      panelLang: 'Мова панелі', fail2: 'Помилка: ', mapView: 'Вигляд мапи', v3db: '3D + будівлі', noWebGL: 'У цьому браузері немає WebGL: мапу не намалювати. Потрібен сучасний Chrome, Edge, Firefox або Safari.', noDem: 'У цьому файлі мапи немає висот: 3D неможливе.', noBld: 'У цьому файлі мапи ще немає будівель: експортуйте його знову в sich-map.',
      files: 'ФАЙЛИ', filesSub: 'SD-карта: мапи, треки, історія чату', update: 'ОНОВЛЕННЯ', updateSub: 'прошивка й вебпанель, з автоматичним відкатом', device_s: 'ПРИСТ.', update_s: 'ОНОВ.',
      nav: 'НАВІГАЦІЯ', nav_s: 'НАВ.', navSub: 'компас, власна позиція і радар вузлів', cmp: 'КОМПАС', hdg: 'курс', chipL: 'чип',
      calOk: 'відкалібровано', calNo: 'не відкалібровано', calWait: 'поверніть пристрій для калібрування', calHow: 'Повільно поверніть пристрій на повне коло, тримаючи рівно, подалі від металу.', calBtn: 'Калібрувати заново', calDone: 'Калібрування почалося: поверніть пристрій на повне коло.',
      noCmp: 'Компас не відповідає на шині I2C.', cmpRetry: 'Шукати ще раз', hsLog: 'ЖУРНАЛ ТОЧКИ ДОСТУПУ', hsH: 'Що робив кожен телефон, підключаючись до точки: чому вікно входу відкрилось чи ні. Найновіше зверху.', hsNone: 'Поки порожньо: підключіться до точки телефоном.', hsClear: 'Очистити', skyL: 'СУПУТНИКИ', skyH: 'сигнал у dB-Hz; яскраві — у фіксі', skyNone: 'Супутників ще не видно.', inFix: 'у фіксі', heard: 'чути', inView: 'видно', loc: 'ЛОКАЦІЯ', share: 'передача позиції', sendPos: 'Надіслати позицію зараз', posSent: 'Позицію надіслано в мережу.', onMap: 'Показати на карті',
      radar: 'РАДАР', rng: 'радіус', auto: 'авто', noRadarPos: 'Ще немає власної позиції: радару потрібна GPS-позиція (або остання збережена).', noRadarNodes: 'Жоден вузол ще не надіслав своєї позиції.', outside: 'поза радіусом', northUp: 'північ угорі',
      monitor: 'LORA МОНІТОР', monitor_s: 'МОН.', monitorSub: 'кожен пакет, який чує радіо, нові зверху', rxL: 'прийнято пакетів', crcL: 'помилок CRC', pause: 'Пауза', resume: 'Продовжити',
      ageCol: 'коли', fromCol: 'від', toCol: 'кому', typeCol: 'тип', lenCol: 'байт', allL: 'усім', crcBad: 'збій CRC', toRadio: 'Налаштування радіо',
      noPkts: 'Ще не чути жодного пакета. Тут з’явиться інший вузол SICH чи Meshtastic на тому ж профілі.', radioOffH: 'LoRa вимкнено.', radioFailH: 'Радіо не запустилось: ',
      orlyk: 'ОРЛИК', orlContacts: 'контакти', orlInvite: '+ Запросити', orlJoin: '+ Додати за кодом', orlSettings: 'Налаштування', orlContact: 'Контакт',
      orlNoContacts: 'Контактів ще немає. Запросіть когось або додайте їхній код.', orlCheck: 'звірте номер безпеки', orlIsOn: 'увімкнено', orlIsOff: 'вимкнено', orlEvery: 'кожні',
      orlOff: 'вимкнено', orlNoWifi: 'немає Wi-Fi чи телефона', orlNoStore: 'немає картки для ключів', orlConnecting: 'з\'єднання', orlOnline: 'онлайн', orlOnlinePhone: 'онлайн через телефон', orlError: 'помилка сервера',
      orlNoMem: 'не запустився', orlNoMemL: 'ОРЛИК не запустився на пристрої: не вистачило пам\'яті.',
      orlInviteH: 'Запросити', orlValid: 'діє', orlTellCode: 'Скажіть цей код (або дайте відсканувати QR):', orlTheyDo: 'Вони відкривають ОРЛИК > + Додати за кодом на своєму пристрої чи в панелі. Код діє один раз, 10 хвилин.',
      orlWaitThem: 'чекаю інший пристрій…', orlWaitJoin: 'з\'єднуюсь…', orlFinishing: 'відповіли: завершую…', orlWaitWifi: 'немає інтернету: Wi-Fi або застосунок SICH Mesh на телефоні',
      orlNobody: 'Ніхто не підключився', orlCodeGone: 'Код більше не діє.', orlNewCode: 'Новий код',
      orlJoinH: 'Додати за кодом', orlJoinSub: 'код з їхнього екрана', orlTheirCode: 'Їхній код із 12 символів', orlConnect: 'З\'єднати', orlCodeSent: 'Код надіслано',
      orlJoinNote: 'Літери й цифри; дефіси, пробіли й малі літери не заважають.', orlNoAnswer: 'Немає відповіді: перевірте код (діє один раз, 10 хвилин).',
      orlPace: 'Ритм', orlPaceNote: 'Пристрій обмінюється з сервером з таким інтервалом, є повідомлення чи ні: ніхто не знає, коли ви пишете. 5 с відповідає найшвидше, 30 с береже батарею.',
      orlServer: 'Сервер', orlServerNote: 'Сервер лише передає запечатані кадри однакового розміру й тримає їх 60 секунд; він не бачить ні імен, ні текстів, ні хто з ким говорить. Будь-хто може підняти свій (sich-relay).',
      orlAbout: 'Анонімний чат через інтернет: з будь-якої точки в будь-яку, якщо в пристрою є Wi-Fi.', orlAbout2: 'Наскрізне шифрування на самих пристроях (Noise + Double Ratchet); сервер нічого не зберігає. Почніть з + Запросити або + Додати за кодом.',
      orlTurnOn: 'Увімкнути ОРЛИК', orlSafety: 'Номер безпеки', orlSameQ: 'Ті самі цифри на обох екранах?', orlSameHow: 'Звірте наживо або дзвінком. Різні цифри означають, що хтось посередині.',
      orlName: 'Ім\'я для цього контакту', orlNameP: 'ім\'я, яке бачите лише ви', orlSame: '✓ Однакові', orlSave: '✓ Зберегти', orlDiff: '✕ Різні', orlDiffNote: '«Різні» видаляє контакт (натиснути двічі).',
      orlChecked: 'Звірено раніше.', orlToChat: '◀ До розмови', orlDelAgain: 'Ще раз = видалити', orlDeleted: 'Контакт видалено', orlDelete: 'Видалити', orlNameLong: 'Задовге ім\'я (23 байти).',
      orlE2E: 'наскрізне шифрування', orlNoMsgs: 'Повідомлень ще немає. Сервер нічого не зберігає: тексти живуть лише на двох пристроях.',
      orlSt0: 'у черзі: чекає сервер', orlSt1: 'надіслано', orlSt2: 'доставлено', orlSt3: 'не доставлено за 24 год',
      feed: 'УСІ ПОВІДОМЛЕННЯ', feed_s: 'УСІ', feedSub: 'одна стрічка всіх текстів, які чуло радіо, нові зверху', noFeed: 'Ще нічого не прийшло: сюди потрапляє кожен текст з мережі.', reply: 'Відповісти', msgsL: 'повідомлень',
      diag: 'ДІАГНОСТИКА', diag_s: 'ДІАГ.', diagSub: 'компоненти, пам’ять і чому пристрій востаннє перезапускався', parts: 'КОМПОНЕНТИ', i2cL: 'шина I2C', i2cNone: 'ніхто не відповідає', lastR: 'ОСТАННІЙ ПЕРЕЗАПУСК', normal: 'звичайний старт',
      dumpL: 'дамп збою', dumpH: 'Надішліть це розробнику: адреси вказують точне місце в прошивці.', mem: 'ПАМ’ЯТЬ', heapMin: 'найменше вільної RAM', block: 'найбільший внутрішній блок', cpu: 'процесор',
      p_mcu: 'Процесор', p_display: 'Дисплей', p_lora868: 'LoRa 868', p_lora433: 'LoRa 433', p_gps: 'GPS', p_compass: 'Компас', p_knob: 'Ручка', p_keyboard: 'Клавіатура', p_audio: 'Аудіо', p_sd: 'microSD',
      s_ok: 'OK', s_missing: 'немає', s_onair: 'в ефірі', s_off: 'вимк', s_found: 'є', s_calibrated: 'відкаліб.', s_fail: 'збій',
      noCardH: 'Вставте microSD-карту: на ній мапи, треки та історія чату.', freeL: 'вільно', maps: 'МАПИ', tracks: 'ТРЕКИ',
      encT: 'ШИФРУВАННЯ', encH: 'Історія чату, треки й панель зашифровані під цей пристрій. Вийнята карта нічого не покаже; тут завантажуються звичайні файли.', noKeyH: 'Немає ключа пристрою: історія зберігається лише в пам’яті.',
      relief: 'рельєф', activeMap: 'АКТИВНА', badMap: 'ПОШКОДЖЕНА', useMap: 'Обрати', del: 'Видалити', delAgain: 'Ще раз', noMaps: 'Мап на карті ще немає.',
      upMap: 'Додати мапу', upMapH: 'Файл .smap із sich-map. Ляже в /maps і стане активною мапою.', chooseSmap: 'Обрати .smap',
      sealed: 'зашифровано', sealing: 'шифрується', dlGpx: 'GPX', noTracks: 'Треків ще немає. Запишіть на пристрої: РОЗРОБНИК › ОБСТЕЖЕННЯ.',
      chatHist: 'ІСТОРІЯ ЧАТУ', msgsN: '%1 повідомлень у %2 розмовах', chatSealed: 'зашифровано на карті', chatEmpty: 'ще нічого не збережено', export: 'Експорт .txt',
      foreignT: 'Історія з іншим ключем', foreignH: 'Збережена до повного стирання флешу: відкрити її вже неможливо.',
      diagT: 'ДІАГНОСТИКА', diagL: 'Звіт діагностики', diagH: 'Версії, радіо, пам’ять, карта. Без паролів і позиції: можна надсилати в підтримку.',
      uploading: 'Завантаження', cancel: 'Скасувати', mapUsed: 'Мапу змінено.', busyUp: 'Уже йде інше завантаження.', badName: 'Перейменуйте файл: латиниця, цифри, . _ - і .smap у кінці.',
      noSpace: 'Замало вільного місця на карті', notSmap: 'Це не файл мапи SICH (.smap із sich-map).', finishing: 'Перевіряю мапу…', mapUploaded: 'Мапу завантажено, вона активна.', upBroke: 'Завантаження обірвалося.', noClock: 'без годинника',
      fwE1: 'Це не файл прошивки SICH (.sfw).', fwE2: 'Підпис недійсний: приймається лише офіційна прошивка SICH.', fwE3: 'Ця прошивка для іншої ревізії плати.', fwE4: 'Неправильний розмір файлу.',
      fwE5: 'Файл неповний.', fwE6: 'Образ не підходить цьому чипу.', fwE7: 'Уже йде інше оновлення.', fwE8: 'Помилка запису у флеш. Нічого не змінено: лишається поточна прошивка.',
      fwE9: 'Файл пошкоджений (хеш). Нічого не змінено.', fwE10: 'Образ не пройшов перевірку. Нічого не змінено.', fwE11: 'Ця прошивка вже працює.',
      fwNote: 'ОСТАННЯ ПОДІЯ', checking: 'ПЕРЕВІРКА', confirmed: 'ПІДТВЕРДЖЕНО', unknownBuild: 'невідома збірка', broken: 'не запустилась', none2: 'немає',
      firmware: 'ПРОШИВКА', version: 'версія', built: 'зібрано', board: 'плата', buildId: 'збірка', prevFw: 'попередня', rollback: 'Повернутися до',
      rollAgain: 'Ще раз, щоб перезапустити', rollBack: 'Запускаю попередню прошивку.',
      webPanel: 'ВЕБПАНЕЛЬ', panelH: 'Лежить на SD-карті (зашифрована) і в пам’яті пристрою. Новіший sich-web.pkg її замінює, старіший не приймається.', choosePkg: 'Обрати .pkg', pkgOk: 'Панель %1 встановлено. Перезавантажую…',
      fwUp: 'ВСТАНОВИТИ ПРОШИВКУ', fwH: 'Файл .sfw з релізу SICH-{dev}. Його перевіряють до того, як щось буде записано.', chooseSfw: 'Обрати .sfw',
      file: 'файл', size: 'розмір', install: 'Встановити й перезапустити', fwKeeps: 'Налаштування, історія чату, мапи й ключ пристрою зберігаються.',
      fwOtherRev: 'Цей файл для плат %1; цьому пристрою потрібен %2.', fwOlder: 'Це старіша версія, ніж та, що працює.', fwSame: 'Це та сама версія, що працює зараз.',
      fwSos: 'Увімкнено SOS: оновіть після його скасування.', fwWait: 'Поточна прошивка ще перевіряється: встановлення через %1 с.', tooBig: 'Мапи від 2 ГБ не підтримуються: експортуйте меншу область у sich-map.', fwSending: 'Надсилаю і записую', fwVerify: 'Перевіряю образ…', fwDont: 'Не закривайте сторінку й не вимикайте пристрій.',
      fwOk: 'Прошивку перевірено.', fwReady: 'Прошивку %1 записано. Вона запуститься після перезапуску.', restartNow: 'Перезапустити', fwBack: 'Панель повернеться приблизно за 30 с: увійдіть знову, щоб побачити результат.', noBack: 'Пристрій не повернувся за 2 хв. Подивіться на його екран.',
      safetyT: 'ЧОМУ ЦЕ БЕЗПЕЧНО', safe1: 'Приймається лише прошивка з підписом SICH; файл перевіряється двічі (підпис, потім увесь образ).',
      safe2: 'Вона пишеться поруч із робочою: висмикнутий кабель чи обірване завантаження нічого не змінюють.',
      safe3: 'Нова прошивка 30 с працює на пробі. Якщо зависне чи перезапуститься, пристрій сам повернеться до попередньої.',
      safe4: 'Платам rev 1.x і rev 3.x потрібні різні файли: панель показує, який потрібен цьому пристрою.',
      safe4one: 'Один файл підходить для будь-якої плати SICH-{dev}.'
    }
  };
  var lang = null;
  try { lang = localStorage.getItem('sich.lang'); } catch (e) { }
  function L() { return T[lang] ? lang : 'en'; }
  var DEV = 'P4';                       // the device this panel runs on: the firmware says it in /api/auth ("S3"); older ones (P4) do not
  function setBoard(b) { if (!b || b === DEV) return; DEV = b; document.title = 'SICH-' + DEV; var s = document.querySelector('.login .sub'); if (s) s.textContent = t('panel'); }
  function t(k) { var v = T[L()][k]; if (v == null) v = T.en[k]; return typeof v === 'string' ? v.replace(/\{dev\}/g, DEV) : v; }
  function setLang(l) { lang = l; try { localStorage.setItem('sich.lang', l); } catch (e) { } document.documentElement.lang = l === 'uk' ? 'uk' : 'en'; }

  // ------------------------------------------------------------------ state
  var S = { otp: false, pwOff: false, useCode: true, status: null, device: null, wifi: null, route: 'status', ws: null, wsOk: false, inApp: false, booted: false,
            utcOff: null, upAt: 0, pollT: 0, scanPoll: 0, selNet: null };
  var app = $('#app');

  function api(path, body) {
    var o = { headers: { 'X-SICH': '1' }, credentials: 'same-origin', cache: 'no-store' };
    if (body !== undefined) { o.method = 'POST'; o.headers['Content-Type'] = 'application/json'; o.body = JSON.stringify(body); }
    return fetch(path, o).then(function (r) {
      return r.json().catch(function () { return {}; }).then(function (j) {
        if (r.status === 401 && path.indexOf('/api/login') !== 0 && path.indexOf('/api/password') !== 0) { showLogin(t('loggedOut')); throw new Error('login'); }
        if (!r.ok) { var e = new Error(j.error || ('HTTP ' + r.status)); e.status = r.status; e.data = j; throw e; }
        if (j && typeof j.board === 'string') setBoard(j.board);
        return j;
      });
    });
  }

  // ------------------------------------------------------------------ helpers
  function cc(cls, inner, extra) { return '<div class="cc ' + (cls || '') + '"' + (extra || '') + '><div class="ci">' + inner + '</div></div>'; }
  function fmtMHz(f) { return (+f).toFixed(3).replace(/0+$/, '').replace(/\.$/, ''); }
  function fmtBytes(b) { if (b == null) return '–'; if (b >= 1e9) return (b / 1e9).toFixed(1) + ' GB'; if (b >= 1e6) return (b / 1e6).toFixed(1) + ' MB'; return Math.round(b / 1024) + ' KB'; }
  function fmtDur(s) { s = Math.max(0, Math.floor(s)); var d = Math.floor(s / 86400), h = Math.floor(s / 3600) % 24, m = Math.floor(s / 60) % 60, x = s % 60;
    var p = function (n) { return (n < 10 ? '0' : '') + n; }; return (d ? d + 'd ' : '') + p(h) + ':' + p(m) + ':' + p(x); }
  function fmtLL(la, lo) { return Math.abs(la).toFixed(5) + (la >= 0 ? 'N' : 'S') + '  ' + Math.abs(lo).toFixed(5) + (lo >= 0 ? 'E' : 'W'); }
  function ver(v) { return v ? 'v' + Math.floor(v / 100) + '.' + ('0' + v % 100).slice(-2) : '–'; }
  function na(x) { return '<span class="na">' + esc(x || '–') + '</span>'; }
  function stName(st) { return { CLEAR: 'CLEAR', SUSPECT: 'SUSPECT', JAMMING: t('jam'), 'NO DATA': t('noData') }[st] || st; }

  // ------------------------------------------------------------------ login
  var lockTimer = 0;
  function showLogin(msg) {
    S.inApp = false; stopPages(); clearInterval(MP.t); if (MP.map) { MP.map.remove(); MP.map = null; } clearInterval(N.t); clearTimeout(N.pingT); clearTimeout(S.radioT); clearTimeout(U.t);
    if (F.up && F.up.p) { try { F.up.p.xhr.abort(); } catch (e) { } } F.up = null;
    if (S.ws) { try { S.ws.onclose = null; S.ws.close(); } catch (e) { } S.ws = null; }
    clearInterval(S.pollT);
    var code = S.pwOff || (S.otp && S.useCode);               // the firmware offers a one-time code on its screen (S3): typed instead of the password
    app.innerHTML = '<div class="login">' + cc('', '<div class="hazard thin"></div><div class="mark">SICH</div><div class="sub">' + esc(t('panel')) + '</div>' +
      '<form id="lf" autocomplete="on"><label for="pw">' + esc(t(code ? 'codeL' : 'pw')) + '</label>' +
      (code ? '<input id="pw" class="field" type="text" inputmode="numeric" pattern="[0-9 ]{6,7}" maxlength="7" autocomplete="one-time-code" placeholder="000000" required>'
            : '<input id="pw" class="field" type="password" autocomplete="current-password" required>') +
      '<div class="err" id="lerr" role="alert">' + esc(msg || '') + '</div>' +
      '<div class="act"><button class="btn solid" id="lgo"><span>' + esc(t('login')) + '</span></button>' + langSeg() + '</div></form>' +
      '<p class="note">' + esc(t(code ? 'codeWhere' : 'pwWhere')) + '</p>' +
      (S.otp && !S.pwOff ? '<p class="note"><a href="#" id="lsw">' + esc(t(code ? 'usePw' : 'useCode')) + '</a></p>' : '')) + '</div>';
    bindLangSeg(function () { showLogin(); });
    var sw = $('#lsw'); if (sw) sw.addEventListener('click', function (e) { e.preventDefault(); S.useCode = !code; showLogin(); });
    $('#lf').addEventListener('submit', function (e) { e.preventDefault(); doLogin(); });
    $('#pw').focus();
    api('/api/auth').then(function (a) {
      if (a.lock) lockout(a.lock);
      var had = !!S.otp, hadOff = !!S.pwOff; S.otp = !!a.otp; S.pwOff = a.pw === false;
      if (S.otp !== had || S.pwOff !== hadOff) showLogin(msg);          // first answer: the code field instead of the password (or back)
    }).catch(function () { });
  }
  function lockout(ms) {
    var until = Date.now() + ms, err = $('#lerr'), b = $('#lgo');
    clearInterval(lockTimer);
    function tick() {
      var left = Math.max(0, until - Date.now()), s = Math.ceil(left / 1000);
      if (!err) return;
      if (!left) { clearInterval(lockTimer); err.textContent = ''; if (b) b.disabled = false;
        if (S.pwOff || (S.otp && S.useCode)) api('/api/auth').catch(function () { });   // the device shows a code again
        return; }
      err.textContent = t('locked') + Math.floor(s / 60) + ':' + ('0' + s % 60).slice(-2); if (b) b.disabled = true;
    }
    tick(); lockTimer = setInterval(tick, 500);
  }
  function doLogin() {
    var pw = $('#pw').value, err = $('#lerr'), b = $('#lgo');
    if (!pw) return;
    b.disabled = true; b.firstChild.textContent = t('checking'); err.textContent = '';
    api('/api/auth').then(function (a) {
      if (a.lock) { lockout(a.lock); throw 0; }
      if (a.in) { startApp(); throw 0; }                        // already logged in (another tab)
      S.otp = !!a.otp; S.pwOff = a.pw === false;                 // decided from this answer, not an older one
      var useOtp = !!a.otp && (S.useCode || S.pwOff), c = useOtp ? { salt: a.otp.salt, iter: a.otp.iter, nonce: a.nonce } : a;
      if ((useOtp && a.otp.fresh) || (S.pwOff && !a.otp)) throw 1;   // the device made a new code just now: the typed one is older
      if (useOtp) pw = pw.replace(/\s+/g, '');
      return new Promise(function (res) { setTimeout(function () { res(SC.proof(pw, c)); }, 30); }).then(function (p) {
        return api('/api/login', { nonce: a.nonce, proof: p });
      });
    }).then(function () { startApp(); }).catch(function (e) {
      if (e === 0) return;
      b.disabled = false; b.firstChild.textContent = t('login');
      if (e === 1 || (e.status === 401 && e.data && e.data.error === 'code expired')) { err.textContent = t('codeNew'); $('#pw').value = ''; $('#pw').focus(); return; }
      if (e.status === 429 || (e.data && e.data.lock)) lockout(e.data.lock);
      else if (e.status === 403) err.textContent = t(S.pwOff || (S.otp && S.useCode) ? 'wrongCode' : 'wrong');
      else if (e.status === 401) err.textContent = t('expired');
      else err.textContent = t('noLink');
      $('#pw').select();
    });
  }
  function langSeg() {
    return '<div class="seg" role="group" aria-label="' + esc(t('panelLang')) + '"><button type="button" data-l="en" aria-pressed="' + (L() === 'en') + '">EN</button><button type="button" data-l="uk" aria-pressed="' + (L() === 'uk') + '">UA</button></div>';
  }
  function bindLangSeg(after, root) {
    Array.prototype.forEach.call((root || document).querySelectorAll('.seg [data-l]'), function (b) {
      b.addEventListener('click', function () { setLang(b.getAttribute('data-l')); after(); });
    });
  }

  // ------------------------------------------------------------------ the app shell
  function startApp() {
    S.inApp = true;
    var routes = [['status', '01'], ['chat', '02'], ['orlyk', '02'], ['feed', '03'], ['map', '04'], ['nav', '05'], ['nodes', '06'], ['monitor', '07'], ['radio', '08'], ['device', '09'], ['diag', '10'], ['files', '11'], ['update', '12']];
    if (DEV === 'P4') routes = routes.filter(function (r) { return ['feed', 'nav', 'monitor', 'diag', 'orlyk'].indexOf(r[0]) < 0; });   // pages of the S3 firmware
    routes.forEach(function (r, i) { r[1] = ('0' + (i + 1)).slice(-2); });
    app.innerHTML = '<header class="bar"><div class="bar-in"><div class="mark">SICH</div><div class="who" id="who"></div>' +
      '<div class="clock" id="clock">--:--</div><i class="brk"></i><div class="flags" id="flags"></div><div class="meters" id="meters"></div>' +
      '<span class="live" id="live">' + esc(t('offline')) + '</span><button class="linkbtn" id="out">' + esc(t('logout')) + '</button></div><div class="hazard"></div></header>' +
      '<div class="shell"><nav class="rail" aria-label="sections">' + routes.map(function (r) {
        var sh = T[L()][r[0] + '_s'] || t(r[0]);
        return '<a href="#/' + r[0] + '" data-r="' + r[0] + '"><span class="n">' + r[1] + '</span><span class="lf">' + esc(t(r[0])) + '</span><span class="ls">' + esc(sh) + '</span>' + (r[0] === 'chat' || r[0] === 'orlyk' ? '<span class="badge" style="display:none"></span>' : '') + '</a>';
      }).join('') + '<div class="rail-foot"><div id="rf"></div><div style="margin-top:10px">' + langSeg() + '</div></div></nav><main id="main" tabindex="-1"></main></div>';
    bindLangSeg(function () { startApp(); });
    $('#out').addEventListener('click', function () { api('/api/logout', {}).catch(function () { }).then(function () { showLogin(); }); });
    window.onhashchange = route;
    route();
    connectWs();
    api('/api/status').then(function (s) { onStatus(s); }).catch(function () { });
    clearInterval(S.pollT);
    S.pollT = setInterval(function () {
      tickClock();
      if (!S.wsOk && S.inApp && document.visibilityState === 'visible' && Date.now() - (S.lastPoll || 0) > 3000) {
        S.lastPoll = Date.now(); api('/api/status').then(onStatus).catch(function () { });
      }
    }, 1000);
  }
  function route() {
    var full = (location.hash.replace(/^#\/?/, '') || 'status'), parts = full.split('/'), r = parts[0], arg = null;
    try { arg = parts[1] ? decodeURIComponent(parts[1]) : null; } catch (x) { arg = null; }
    if (['status', 'device', 'radio', 'chat', 'orlyk', 'nodes', 'map', 'files', 'update', 'nav', 'monitor', 'feed', 'diag'].indexOf(r) < 0) r = 'status';
    if (r !== 'map' && MP.map) { MP.map.remove(); MP.map = null; clearInterval(MP.t); }
    clearTimeout(S.radioT); clearInterval(N.t); clearTimeout(N.pingT); clearTimeout(U.t); stopPages();
    S.route = r;
    Array.prototype.forEach.call(document.querySelectorAll('nav.rail a'), function (a) {
      if (a.getAttribute('data-r') === r) a.setAttribute('aria-current', 'page'); else a.removeAttribute('aria-current');
    });
    var m = $('#main');
    if (r === 'status') { renderStatus(); }
    else if (r === 'radio') { m.innerHTML = head('radio', 'radioSub') + '<div id="rad"></div>'; R.form = null; loadRadio(); }
    else if (r === 'chat') { openChat(arg); }
    else if (r === 'orlyk') { openOrlyk(arg); }
    else if (r === 'map') { openMap(); }
    else if (r === 'nodes') { if (!arg || arg !== N.sel) N.ping = null; openNodes(arg); }
    else if (r === 'files') { openFiles(); }
    else if (r === 'update') { openUpdate(); }
    else if (r === 'nav') { openNav(); }
    else if (r === 'monitor') { openMonitor(); }
    else if (r === 'feed') { openFeed(); }
    else if (r === 'diag') { openDiag(); }
    else { m.innerHTML = head('device', 'deviceSub') + '<div id="dev"></div>'; loadDevice(); }
    m.focus({ preventScroll: true });
  }
  function head(k, sub) { return '<div class="pagehead"><h1>' + esc(t(k)) + '</h1><p>' + esc(t(sub)) + '</p></div>'; }

  function connectWs() {
    if (S.ws || !S.inApp) return;
    var ws; try { ws = new WebSocket((location.protocol === 'https:' ? 'wss://' : 'ws://') + location.host + '/ws'); } catch (e) { return; }
    S.ws = ws;
    ws.onopen = function () { S.wsOk = true; liveInd(); };
    ws.onmessage = function (e) {
      var m; try { m = JSON.parse(e.data); } catch (x) { return; }
      if (m.t === 'status') onStatus(m);
      else if (m.t === 'chat') onChatEvent(m);
      else if (m.t === 'logout') showLogin(t('loggedOut'));
    };
    ws.onclose = function () {
      S.ws = null; S.wsOk = false; liveInd();
      if (!S.inApp) return;
      setTimeout(function () {
        if (!S.inApp) return;
        api('/api/auth').then(function (a) { if (!a.in) showLogin(t('loggedOut')); else connectWs(); }).catch(function () { setTimeout(connectWs, 3000); });
      }, 2000);
    };
  }
  function liveInd() { var l = $('#live'); if (!l) return; l.className = 'live' + (S.wsOk ? ' on' : ''); l.textContent = S.wsOk ? t('live') : t('offline'); }

  function onStatus(s) {
    S.status = s;
    if (lang == null && s.node && s.node.lang) { setLang(s.node.lang); if (S.inApp) { startApp(); return; } }
    S.upAt = Date.now() - s.node.up * 1000;
    S.utcOff = s.node.utc ? s.node.utc - Date.now() / 1000 : null;
    renderBar();
    onOrlykStatus(s.orlyk);
    if (S.route === 'status') renderStatus();
  }
  function tickClock() {
    var c = $('#clock'); if (!c || !S.status) return;
    if (S.utcOff == null) { c.textContent = '--:--'; }
    else {
      var d = new Date((Date.now() / 1000 + S.utcOff + S.status.gps.tz * 3600) * 1000);
      c.textContent = ('0' + d.getUTCHours()).slice(-2) + ':' + ('0' + d.getUTCMinutes()).slice(-2) + ':' + ('0' + d.getUTCSeconds()).slice(-2);
    }
    var u = $('#upv'); if (u) u.textContent = fmtDur((Date.now() - S.upAt) / 1000);
  }
  function fitHdr() {                     // phones: the chat fills what the header and the bottom bar leave
    var b = document.querySelector('.bar'), n = document.querySelector('nav.rail');
    if (b && n) document.documentElement.style.setProperty('--hdr', (b.offsetHeight + (getComputedStyle(n).position === 'fixed' ? n.offsetHeight : 0)) + 'px');
  }
  window.addEventListener('resize', function () { fitHdr(); });
  function renderBar() {
    var s = S.status; if (!s || !$('#who')) return;
    $('#who').innerHTML = esc(s.node.name) + '<small>' + esc(s.node.id) + '</small>';
    var f = '';
    if (s.sos.active) f += '<span class="chip lit">SOS</span>';
    else if (s.sos.heard) f += '<span class="chip warn">SOS ' + s.sos.heard + '</span>';
    if (s.ew.overall === 'JAMMING') f += '<span class="chip lit">EW</span>'; else if (s.ew.overall === 'SUSPECT') f += '<span class="chip warn">EW</span>';
    if (s.xfer) f += '<span class="chip warn">' + esc(/^firmware/.test(s.xfer.what) ? 'FW' : 'UP') + ' ' + s.xfer.pct + '%</span>';
    if (s.node.fwCheck) f += '<span class="chip warn">FW ' + esc(t('checking')) + '</span>';
    $('#flags').innerHTML = f;
    var g = !s.gps.on ? 'GPS OFF' : s.gps.fix ? 'GPS ' + s.gps.sats : 'GPS --';
    var l = s.lora.paused ? 'LoRa EW' : !s.lora.ok ? 'LoRa OFF' : 'LoRa ON';
    $('#meters').innerHTML = '<span>' + g + '</span><span>' + l + '</span>';
    badge(s.lora.unread); if (s.orlyk) orlBadge(s.orlyk.unread);
    fitHdr();
    $('#rf').innerHTML = esc(t('fw')) + ' ' + esc(s.node.fw) + '<br>' + esc(t('pnl')) + ' ' + ver(s.node.panel) + '<br>S/N ' + esc(s.node.sn);
    tickClock(); liveInd();
  }

  // ------------------------------------------------------------------ STATUS
  function spark(hist, base, st) {
    var W = 300, H = 54, lo = -125, hi = -75;
    var y = function (d) { var v = (d - lo) / (hi - lo); v = Math.max(0, Math.min(1, v)); return (H - 2 - v * (H - 6)).toFixed(1); };
    var out = '<svg viewBox="0 0 ' + W + ' ' + H + '" preserveAspectRatio="none" aria-hidden="true">';
    out += '<rect x="0" y="0" width="' + W + '" height="' + H + '" fill="rgba(143,227,136,.04)"/>';
    if (base != null) out += '<line x1="0" x2="' + W + '" y1="' + y(base + 15) + '" y2="' + y(base + 15) + '" stroke="#d2ffb0" stroke-opacity=".6" stroke-dasharray="3 4" vector-effect="non-scaling-stroke"/>';
    if (hist && hist.length > 1) {
      var n = hist.length, pts = hist.map(function (d, i) { return ((60 - n + i) * W / 59).toFixed(1) + ',' + y(d); }).join(' ');
      out += '<polyline points="' + pts + '" fill="none" stroke="' + (st === 'JAMMING' ? '#d2ffb0' : '#8fe388') + '" stroke-width="1.6" vector-effect="non-scaling-stroke"/>';
    }
    return out + '</svg>';
  }
  function band(b, label, extra) {
    var chip = !b.avail ? '<span class="chip dim">' + esc(extra.off) + '</span>'
      : b.state === 'JAMMING' ? '<span class="chip lit">' + esc(stName(b.state)) + '</span>'
      : b.state === 'SUSPECT' ? '<span class="chip warn">' + esc(stName(b.state)) + '</span>'
      : '<span class="chip' + (b.state === 'NO DATA' ? ' dim' : '') + '">' + esc(stName(b.state)) + '</span>';
    return '<div class="band"><div class="top"><span>' + esc(label) + '</span>' + chip + '</div>' +
      '<div class="nz">' + (b.noise != null ? Math.round(b.noise) + ' <small>dBm ' + esc(t('noise')) + '</small>' : na(b.avail ? t('learning') : t('noData'))) + '</div>' +
      spark(b.hist, b.base, b.state) +
      '<div class="sub"><span>' + esc(t('base')) + ' ' + (b.base != null ? Math.round(b.base) + ' dBm' : esc(t('learning'))) + '</span><span>' + (extra.right || '') + '</span></div></div>';
  }
  function kv(rows) { return '<dl class="kv">' + rows.map(function (r) { return '<dt>' + esc(r[0]) + '</dt><dd' + (r[2] ? ' class="big"' : '') + '>' + r[1] + '</dd>'; }).join('') + '</dl>'; }
  function meter(label, used, total, txt) {
    var p = total ? Math.min(100, used * 100 / total) : 0;
    return '<div class="meter"><div class="mrow"><span>' + esc(label) + '</span><b>' + txt + '</b></div><div class="track"><i class="' + (p > 85 ? 'hi' : '') + '" style="width:' + p.toFixed(1) + '%"></i></div></div>';
  }
  function chip(on, okTxt, offTxt, lit) { return '<span class="chip' + (lit ? ' lit' : on ? '' : ' dim') + '">' + esc(on ? okTxt : offTxt) + '</span>'; }

  function renderStatus() {
    var m = $('#main'); if (!m || S.route !== 'status') return;
    var s = S.status;
    if (!s) { m.innerHTML = head('status', 'statusSub') + cc('plate', '<p class="na">…</p>'); return; }
    var h = head('status', 'statusSub');
    // alerts
    if (s.sos.active) h += cc('alert', '<b>' + esc(t('sosOn')) + '</b><span>' + esc(s.sos.type) + '</span><span>' + esc(t('sent')) + ' ' + s.sos.sent + '</span><span>' + esc(t('answered')) + ' ' + s.sos.acks + '</span><span>' + fmtDur(s.sos.for) + '</span>');
    else if (s.sos.heard) h += cc('alert', '<b>' + esc(t('sosHeard')) + ' × ' + s.sos.heard + '</b><span>' + esc(t('sosHeardTxt')) + '</span>');
    if (s.ew.overall === 'JAMMING') {
      var jb = []; if (s.ew.b868.state === 'JAMMING') jb.push('868'); if (s.ew.b433.state === 'JAMMING') jb.push('433');
      h += cc('alert', '<b>' + esc(t('jam')) + ' · ' + jb.join(' + ') + ' MHz</b><span>' + esc(t('jamTxt')) + '</span>');
    }
    // hero
    var tests = [
      [t('test')[0], !s.lora.has868 ? t('none') : s.lora.paused ? t('paused') : s.lora.ok ? t('ok') : s.lora.on ? t('fail') : t('off'), s.lora.has868 && s.lora.on && !s.lora.ok && !s.lora.paused],
      [t('test')[1], s.lora.has433 ? t('ok') : t('none'), false],
      [t('test')[2], !s.gps.on ? t('off') : s.gps.fix ? t('fix') : t('search'), false],
      [t('test')[3], s.sd.ok ? t('ok') : t('none'), !s.sd.ok],
      [t('test')[4], s.node.key ? t('ok') : t('missing'), !s.node.key],
      [t('test')[5], s.wifi.connected ? t('ok') : s.wifi.sta ? t('search') : t('off'), false]];
    var boot = !S.booted; S.booted = true;
    h += cc('hero hot', '<div><h2>' + esc(s.node.name) + '</h2><div class="ids"><span>' + esc(s.node.id) + '</span><span>S/N ' + esc(s.node.sn) + '</span><span>' + esc(t('fw')) + ' ' + esc(s.node.fw) + '</span><span>' + esc(t('pnl')) + ' ' + ver(s.node.panel) + '</span></div></div>' +
      '<div class="uptime"><div class="v" id="upv">' + fmtDur((Date.now() - S.upAt) / 1000) + '</div><div class="k">' + esc(t('up')) + '</div></div>' +
      '<ul class="selftest' + (boot ? ' boot' : '') + '">' + tests.map(function (x, i) {
        return '<li' + (boot ? ' style="animation-delay:' + (120 + i * 110) + 'ms"' : '') + '><span>' + esc(x[0]) + '</span><span class="dots"></span><b' + (x[2] ? ' class="bad"' : '') + '>' + esc(x[1]) + '</b></li>';
      }).join('') + '</ul>');
    // plates
    var l = s.lora, airP = l.airLimit ? l.airUsed * 100 / l.airLimit : 0;
    var loraChip = l.paused ? '<span class="chip warn">' + esc(t('paused')) + '</span>' : chip(l.ok, t('on'), l.on ? t('fail') : t('off'));
    var plates = '';
    plates += cc('plate', '<h3>' + esc(t('lora')) + loraChip + '</h3>' + kv([
      [t('freq'), l.has868 ? fmtMHz(l.freq) + ' MHz' : na(t('noModule')), true],
      [t('preset'), esc(l.profile)],
      [t('sf') + ' / ' + t('bw'), 'SF' + l.sf + ' / ' + (+l.bw) + ' kHz'],
      [t('tx'), l.tx + ' dBm'],
      [t('relay'), esc(l.relay ? t('on') : t('off'))],
      [t('heard'), String(l.nodes), true],
      [t('known'), String(l.nodesAll)],
      [t('unread'), String(l.unread)]]) +
      meter(t('air'), l.airUsed, l.airLimit, (l.airUsed / 1000).toFixed(1) + ' / ' + Math.round(l.airLimit / 1000) + ' s · ' + airP.toFixed(0) + '%'));
    var pk = s.ew.b433.peak != null ? t('peak') + ' ' + s.ew.b433.peak + ' @ ' + (+s.ew.b433.peakMHz).toFixed(2) : '';
    plates += cc('plate wide', '<h3>' + esc(t('ew')) + (s.ew.overall === 'JAMMING' ? '<span class="chip lit">' + esc(t('jam')) + '</span>' : s.ew.overall === 'SUSPECT' ? '<span class="chip warn">SUSPECT</span>' : '<span class="chip">CLEAR</span>') + '</h3>' +
      '<div class="bands">' + band(s.ew.b868, '868 MHz · ' + t('own'), { off: t('loraOff'), right: '' }) +
      band(s.ew.b433, '433 MHz · ' + t('band433'), { off: t('noModule'), right: esc(pk) + (s.ew.b433.busy ? ' · ' + t('busy') + ' ' + s.ew.b433.busy + '%' : '') }) + '</div>');
    var g = s.gps, gRows = [];
    if (g.fix) { gRows.push([t('pos'), '<span class="coords">' + fmtLL(g.lat, g.lon) + '</span>', false]); gRows.push([t('alt'), Math.round(g.alt) + ' m']); gRows.push([t('speed'), (+g.kmh).toFixed(1) + ' km/h']); }
    else if (g.lastLat != null) gRows.push([t('lastFix'), fmtLL(g.lastLat, g.lastLon)]);
    else gRows.push([t('pos'), na(t('noData'))]);
    gRows.push([t('sats'), String(g.sats)]);
    gRows.push([t('time'), esc(g.timeOk ? t('gpsTime') : t('noTime')) + ' · UTC' + (g.tz >= 0 ? '+' : '') + g.tz]);
    plates += cc('plate', '<h3>' + esc(t('gps')) + (g.on ? chip(true, g.fix ? t('fix') : t('search'), '', false) : chip(false, '', t('off'))) + '</h3>' + kv(gRows));
    var w = s.wifi;
    plates += cc('plate', '<h3>' + esc(t('net')) + '</h3>' + kv([
      [t('hotspot'), w.ap ? esc(w.apSsid) + ' · ' + w.apClients + ' ' + esc(t('joined')) : na(t('off'))],
      [t('home'), w.connected ? esc(w.ssid) + (w.rssi != null ? ' · ' + w.rssi + ' dBm' : '') : na(w.sta ? t('notConn') : t('staOff'))],
      [t('ip'), [w.ap ? esc(w.apIp) : '', w.connected ? esc(w.ip) : ''].filter(Boolean).join(' · ') || na()],
      [t('name'), esc(w.mdns) + '.local'],
      [t('viewers'), String(s.live)]]));
    var c = s.sd;
    plates += cc('plate', '<h3>' + esc(t('sd')) + chip(c.ok, c.type || 'SD', t('noCard')) + '</h3>' +
      (c.ok ? meter(t('card'), c.used, c.total, fmtBytes(c.used) + ' / ' + fmtBytes(c.total)) : '') +
      '<div style="margin-top:12px">' + kv([[t('panelEnc'), ver(s.node.panel) + ' · ' + esc(t('encrypted'))]]) + '</div>');
    plates += cc('plate', '<h3>' + esc(t('sys')) + '</h3>' + kv([
      [t('heap'), fmtBytes(s.node.heap)],
      [t('key'), esc(s.node.key ? t('ready') : t('missing'))]]) +
      meter(t('psram'), s.node.psram, s.node.psramTotal, fmtBytes(s.node.psram) + ' / ' + fmtBytes(s.node.psramTotal)));
    h += '<div class="grid">' + plates + '</div>';
    var sy = window.scrollY;
    m.innerHTML = h;
    if (window.scrollY !== sy) window.scrollTo(0, sy);
  }

  // ------------------------------------------------------------------ DEVICE
  function loadDevice() {
    Promise.all([api('/api/device'), api('/api/wifi')]).then(function (r) { S.device = r[0]; S.wifi = r[1]; renderDevice(); })
      .catch(function (e) { if (e.message !== 'login') $('#dev').innerHTML = '<p class="msg">' + esc(t('fail2') + e.message) + '</p>'; });
  }
  function row(id, label, help, ctl) {
    return '<div class="row" id="r-' + id + '"><div class="lab"><b>' + esc(label) + '</b>' + (help ? '<span>' + esc(help) + '</span>' : '') + '</div><div class="ctl">' + ctl + '<span class="saved" aria-live="polite"></span></div></div>';
  }
  function sw(id, on, label) { return '<label class="sw"><input type="checkbox" data-k="' + id + '"' + (on ? ' checked' : '') + ' aria-label="' + esc(label) + '"><span></span></label>'; }
  function seg(id, opts, cur) {
    return '<div class="seg" role="group">' + opts.map(function (o) { return '<button type="button" data-k="' + id + '" data-v="' + esc(o[0]) + '" aria-pressed="' + (String(o[0]) === String(cur)) + '">' + esc(o[1]) + '</button>'; }).join('') + '</div>';
  }
  function sel(id, opts, cur, label) {
    return '<select class="field" data-k="' + id + '" aria-label="' + esc(label) + '">' + opts.map(function (o) { return '<option value="' + esc(o[0]) + '"' + (String(o[0]) === String(cur) ? ' selected' : '') + '>' + esc(o[1]) + '</option>'; }).join('') + '</select>';
  }
  function rng(id, v, lo, hi, label) {
    return '<input type="range" data-k="' + id + '" min="' + lo + '" max="' + hi + '" value="' + v + '" style="--p:' + ((v - lo) * 100 / (hi - lo)) + '%" aria-label="' + esc(label) + '"><span class="rv">' + v + '%</span>';
  }
  function renderDevice() {
    var d = S.device, w = S.wifi, box = $('#dev'); if (!box || !d) return;
    var tzs = []; for (var z = -12; z <= 14; z++) tzs.push([z, 'UTC' + (z >= 0 ? '+' : '') + z]);
    var h = '';
    h += cc('sect', '<h3>' + esc(t('sIdent')) + '</h3>' +
      row('name', t('nodeName'), t('nodeNameH') + d.defaultName, '<input class="field" id="nm" maxlength="24" value="' + esc(d.name) + '" aria-label="' + esc(t('nodeName')) + '"><button class="btn" id="nmSave"><span>' + esc(t('save')) + '</span></button>') +
      row('sharePos', t('sharePos'), t('sharePosH'), sw('sharePos', d.sharePos, t('sharePos'))));
    h += cc('sect', '<h3>' + esc(t('sScreen')) + '</h3>' +
      row('lang', t('devLang'), t('devLangH'), seg('lang', [['en', 'English'], ['uk', 'Українська']], d.lang)) +
      row('bright', t('bright'), '', rng('bright', d.bright, 5, 100, t('bright'))) +
      row('screen', t('scrOff'), t('scrOffH'), sel('screen', d.screenOpts.map(function (v, i) { return [i, v ? (v >= 60 ? v / 60 + ' min' : v + ' s') : t('never')]; }), d.screen, t('scrOff'))) +
      row('shade', t('shade'), t('shadeH'), seg('shade', d.shadeOpts.map(function (v, i) { return [i, v + ' s']; }), d.shade)));
    h += cc('sect', '<h3>' + esc(t('sSound')) + '</h3>' +
      row('sound', t('sounds'), t('soundsH'), sw('sound', d.sound, t('sounds'))) +
      row('volume', t('vol'), '', rng('volume', d.volume, 0, 100, t('vol'))));
    h += cc('sect', '<h3>' + esc(t('sVoice')) + '</h3>' +
      row('voiceLen', t('vLen'), '', seg('voiceLen', [[0, '3 s'], [1, '5 s'], [2, '8 s']], d.voiceLen)) +
      row('voiceQ', t('vQ'), t('vQH'), seg('voiceQ', [[0, '700'], [1, '1300'], [2, '2400 bit/s']], d.voiceQ)) +
      row('mic', t('mic'), '', seg('mic', [[0, t('low')], [1, t('mid')], [2, t('high')]], d.mic)) +
      row('autoplay', t('autoplay'), '', sw('autoplay', d.autoplay, t('autoplay'))) +
      row('roger', t('roger'), t('rogerH'), sw('roger', d.roger, t('roger'))));
    h += cc('sect', '<h3>' + esc(t('sPlace')) + '</h3>' +
      row('gps', t('gpsOn'), '', sw('gps', d.gps, t('gpsOn'))) +
      (d.zones ? row('zone', t('utc'), t('zoneH') + (d.summer ? ' · ' + t('summerNow') : ''), sel('zone', d.zones.map(function (z) { return [z.id, z.name]; }), d.zone, t('utc')))
               : row('tz', t('utc'), t('utcH'), sel('tz', tzs, d.tz, t('utc')))));
    h += cc('sect', '<h3>' + esc(t('sAlerts')) + '</h3>' + row('ewAlerts', t('ewAl'), t('ewAlH'), sw('ewAlerts', d.ewAlerts, t('ewAl'))));
    h += cc('sect', '<h3>' + esc(t('sNet')) + '</h3>' +
      row('hotspot', t('hotspotT') + ' · ' + d.apSsid, t('hotspotH'), sw('hotspot', d.hotspot, t('hotspot'))) +
      row('wifi', t('homeWifi'), wifiLine(w), sw('wifiOn', w.sta, t('homeWifi')) + '<button class="btn" id="scan"><span>' + esc(w.scan === 1 ? t('scanning') : t('scan')) + '</span></button>' + (w.ssid ? '<button class="btn quiet" id="forget"><span>' + esc(t('forget')) + '</span></button>' : '')) +
      '<ul class="nets" id="nets">' + netsHtml(w) + '</ul><div id="joinf"></div><div class="msg" style="color:var(--trace)">' + esc(t('radioNote')) + '</div>');
    if (S.pwOff) h += cc('sect', '<h3>' + esc(t('sSec')) + '</h3><div class="msg">' + esc(t('codeOnly')) + '</div>');
    else h += cc('sect', '<h3>' + esc(t('sSec')) + '</h3>' +
      '<form id="pwf" class="inline-form" autocomplete="off"><input class="field" type="password" id="p0" placeholder="' + esc(t('curPw')) + '" autocomplete="current-password" aria-label="' + esc(t('curPw')) + '">' +
      '<input class="field" type="password" id="p1" placeholder="' + esc(t('newPw')) + '" autocomplete="new-password" aria-label="' + esc(t('newPw')) + '">' +
      '<input class="field" type="password" id="p2" placeholder="' + esc(t('newPw2')) + '" autocomplete="new-password" aria-label="' + esc(t('newPw2')) + '">' +
      '<button class="btn" id="pgo"><span>' + esc(t('change')) + '</span></button></form><div class="msg" id="pmsg">' + esc(t('pwRule')) + '</div>');
    h += cc('sect', '<h3>' + esc(t('sMaint')) + '</h3>' +
      row('backup', t('bk'), t('bkH'), '<button class="btn" id="bkb"><span>' + esc(t('bkBtn')) + '</span></button>') +
      row('restore', t('rs'), t('rsH'), '<label class="btn quiet"><span>' + esc(t('rsBtn')) + '</span><input type="file" id="rsf" accept=".json,application/json" class="sr"></label>') +
      row('restart', t('restart'), t('restartH'), '<button class="btn" id="rst"><span>' + esc(t('restart')) + '</span></button>'));
    var sy = window.scrollY;
    box.innerHTML = h;
    window.scrollTo(0, sy);
    bindDevice();
  }
  function wifiLine(w) {
    if (w.connected) return w.ssid + ' · ' + w.ip + (w.rssi != null ? ' · ' + w.rssi + ' dBm' : '');
    if (w.ssid) return w.ssid + ' · ' + (w.sta ? t('connecting') : t('staOff'));
    return t('homeWifiH');
  }
  function netsHtml(w) {
    if (w.scan !== 2 || !w.nets) return '';
    return w.nets.map(function (n) {
      return '<li><button type="button" data-net="' + esc(n.s) + '" data-lock="' + (n.l ? 1 : 0) + '" aria-pressed="' + (S.selNet === n.s) + '"><span>' + esc(n.s) + '</span><span class="r">' + (n.l ? '' : esc(t('open')) + ' · ') + n.r + ' dBm</span></button></li>';
    }).join('');
  }
  function flash(id, ok, msg) {
    var el = document.querySelector('#r-' + id + ' .saved'); if (!el) return;
    el.textContent = ok ? t('saved') : (msg || 'error'); el.className = 'saved ' + (ok ? 'show' : 'err');
    if (ok) setTimeout(function () { el.className = 'saved'; }, 1600);
  }
  function setDev(id, patch) {
    return api('/api/device', patch).then(function (d) { S.device = d; flash(id, true); return d; })
      .catch(function (e) { flash(id, false, e.message); if (e.message !== 'login') setTimeout(renderDevice, 2500); });
  }
  function bindDevice() {
    var box = $('#dev');
    box.querySelectorAll('.sw input[data-k]').forEach(function (i) {
      i.addEventListener('change', function () {
        var k = i.getAttribute('data-k'), o = {};
        if (k === 'wifiOn') { api('/api/wifi/enable', { on: i.checked }).then(function (w) { S.wifi = w; flash('wifi', true); }).catch(function (e) { i.checked = !i.checked; flash('wifi', false, e.message); }); return; }
        o[k] = i.checked; setDev(k, o);
      });
    });
    box.querySelectorAll('.seg button[data-k]').forEach(function (b) {
      b.addEventListener('click', function () {
        var k = b.getAttribute('data-k'), v = b.getAttribute('data-v'), o = {};
        o[k] = k === 'lang' ? v : +v;
        b.parentNode.querySelectorAll('button').forEach(function (x) { x.setAttribute('aria-pressed', String(x === b)); });
        setDev(k, o);
      });
    });
    box.querySelectorAll('select[data-k]').forEach(function (s) {
      s.addEventListener('change', function () { var o = {}; o[s.getAttribute('data-k')] = +s.value; setDev(s.getAttribute('data-k'), o); });
    });
    box.querySelectorAll('input[type=range]').forEach(function (r) {
      var k = r.getAttribute('data-k'), lo = +r.min, hi = +r.max, tmr = 0;
      r.addEventListener('input', function () {
        r.style.setProperty('--p', ((r.value - lo) * 100 / (hi - lo)) + '%'); r.nextSibling.textContent = r.value + '%';
        clearTimeout(tmr); tmr = setTimeout(function () { var o = {}; o[k] = +r.value; setDev(k, o); }, 250);
      });
    });
    var nm = $('#nm');
    function saveName() { setDev('name', { name: nm.value.trim() }).then(function (d) { if (d) nm.value = d.name; }); }
    $('#nmSave').addEventListener('click', saveName);
    nm.addEventListener('keydown', function (e) { if (e.key === 'Enter') saveName(); });
    $('#scan').addEventListener('click', function () {
      api('/api/wifi/scan', {}).then(function (w) { S.wifi = w; renderNets(); pollScan(); }).catch(function (e) { flash('wifi', false, e.message); });
    });
    var fg = $('#forget');
    if (fg) fg.addEventListener('click', function () { api('/api/wifi/forget', {}).then(function (w) { S.wifi = w; renderDevice(); }); });
    bindNets();
    if ($('#pwf')) $('#pwf').addEventListener('submit', function (e) { e.preventDefault(); changePw(); });
    $('#bkb').addEventListener('click', function () {
      api('/api/backup').then(function (j) {
        var d = new Date(), p = function (n) { return ('0' + n).slice(-2); };
        var name = 'sich-' + String(S.device.name || 'p4').replace(/[^A-Za-z0-9_-]+/g, '_') + '-' + d.getFullYear() + p(d.getMonth() + 1) + p(d.getDate()) + '.json';
        var a = document.createElement('a'); a.href = URL.createObjectURL(new Blob([JSON.stringify(j, null, 2)], { type: 'application/json' })); a.download = name;
        document.body.appendChild(a); a.click(); setTimeout(function () { URL.revokeObjectURL(a.href); a.remove(); }, 1000);
        flash('backup', true);
      }).catch(function (e) { flash('backup', false, e.message); });
    });
    $('#rsf').addEventListener('change', function (ev) {
      var f = ev.target.files[0]; if (!f) return;
      f.text().then(function (txt) {
        var j; try { j = JSON.parse(txt); } catch (x) { throw new Error(t('rsBad')); }
        return api('/api/restore', j);
      }).then(function (r) {
        ev.target.value = '';
        toast(t('rsOk') + (r.nameSkipped ? ' ' + t('rsName') : '') + (r.radioOk === false ? ' ' + t('rsRadio') : ''));
        loadDevice();
      }).catch(function (e) { flash('restore', false, e.message); ev.target.value = ''; });
    });
    var rst = $('#rst'), armed = 0;
    rst.addEventListener('click', function () {
      if (Date.now() - armed > 3000) { armed = Date.now(); rst.firstChild.textContent = t('again'); setTimeout(function () { if (rst.isConnected) rst.firstChild.textContent = t('restart'); }, 3000); return; }
      rst.disabled = true; rst.firstChild.textContent = t('restarting');
      api('/api/reboot', {}).catch(function () { });
      setTimeout(function () { location.reload(); }, 22000);
    });
  }
  function renderNets() {
    var w = S.wifi, ul = $('#nets'); if (!ul) return;
    ul.innerHTML = netsHtml(w);
    var b = $('#scan'); if (b) b.firstChild.textContent = w.scan === 1 ? t('scanning') : t('scan');
    var line = document.querySelector('#r-wifi .lab span'); if (line) line.textContent = wifiLine(w);
    bindNets();
  }
  function pollScan() {
    clearTimeout(S.scanPoll);
    S.scanPoll = setTimeout(function () {
      if (S.route !== 'device') return;
      api('/api/wifi').then(function (w) { S.wifi = w; renderNets(); if (w.scan === 1) pollScan(); }).catch(function () { });
    }, 1200);
  }
  function bindNets() {
    document.querySelectorAll('#nets button').forEach(function (b) {
      b.addEventListener('click', function () {
        S.selNet = b.getAttribute('data-net'); var lock = b.getAttribute('data-lock') === '1';
        document.querySelectorAll('#nets button').forEach(function (x) { x.setAttribute('aria-pressed', String(x === b)); });
        var f = $('#joinf');
        f.innerHTML = '<form class="inline-form" id="jf"><b>' + esc(S.selNet) + '</b>' + (lock ? '<input class="field" type="password" id="jp" placeholder="' + esc(t('wifiPw')) + '" aria-label="' + esc(t('wifiPw')) + '" autocomplete="off">' : '') +
          '<button class="btn solid"><span>' + esc(t('connect')) + '</span></button></form><div class="msg" id="jmsg"></div>';
        var jp = $('#jp'); if (jp) jp.focus();
        $('#jf').addEventListener('submit', function (e) {
          e.preventDefault();
          $('#jmsg').textContent = t('connecting');
          api('/api/wifi/connect', { ssid: S.selNet, pass: jp ? jp.value : '' }).then(function (w) {
            S.wifi = w; S.selNet = null;
            setTimeout(function () { api('/api/wifi').then(function (w2) { S.wifi = w2; renderDevice(); }); }, 6000);
            $('#joinf').innerHTML = '<div class="msg">' + esc(t('connecting')) + '</div>';
          }).catch(function (er) { $('#jmsg').textContent = t('fail2') + er.message; });
        });
      });
    });
  }
  function changePw() {
    var p0 = $('#p0').value, p1 = $('#p1').value, p2 = $('#p2').value, msg = $('#pmsg'), b = $('#pgo');
    if (p1.length < 8) { msg.textContent = t('pwShort'); return; }
    if (p1 !== p2) { msg.textContent = t('pwMismatch'); return; }
    b.disabled = true; msg.textContent = t('changing');
    api('/api/auth').then(function (a) {
      return new Promise(function (r) { setTimeout(function () { r(SC.change(p0, p1, a)); }, 30); });
    }).then(function (body) { return api('/api/password', body); })
      .then(function () { showLogin(t('pwChanged')); })
      .catch(function (e) { b.disabled = false; msg.textContent = e.status === 403 ? t('wrong') : t('fail2') + e.message; });
  }



  // ------------------------------------------------------------------ CHAT
  var C = { list: null, peer: null, th: null, rev: -1, busy: false, nodes: null, picking: false };
  var ST_GLYPH = ['⧗', '⧗', '✓', '✓✓', '✕', ''];
  function devNow() { return S.utcOff != null ? Date.now() / 1000 + S.utcOff : null; }
  function ago(sec) {
    if (sec == null) return '–';
    if (sec < 60) return Math.max(0, Math.round(sec)) + ' s';
    if (sec < 3600) return Math.round(sec / 60) + ' min';
    if (sec < 86400) return Math.round(sec / 3600) + ' h';
    return Math.round(sec / 86400) + ' d';
  }
  function clock(ts) {
    if (!ts || !S.status) return '';
    var d = new Date((ts + S.status.gps.tz * 3600) * 1000);
    return ('0' + d.getUTCHours()).slice(-2) + ':' + ('0' + d.getUTCMinutes()).slice(-2);
  }
  function hopTxt(h) { return h === 0 ? t('direct') : h + ' hop'; }
  function u8len(s) { return new TextEncoder().encode(s).length; }
  function parsePt(t) {
    var m = /^(?:◎ )?POINT (-?\d+(?:\.\d+)?)([NS]) (-?\d+(?:\.\d+)?)([EW])/.exec(t || '');
    if (!m) return null;
    return { la: +m[1] * (m[2] === 'S' ? -1 : 1), lo: +m[3] * (m[4] === 'W' ? -1 : 1) };
  }
  function distTo(la, lo) {
    var s = S.status; if (!s || !s.gps) return null;
    var a = s.gps.fix ? [s.gps.lat, s.gps.lon] : s.gps.lastLat != null ? [s.gps.lastLat, s.gps.lastLon] : null;
    if (!a) return null;
    var k = Math.PI / 180, p1 = a[0] * k, p2 = la * k, dp = (la - a[0]) * k, dl = (lo - a[1]) * k;
    var h = Math.sin(dp / 2) * Math.sin(dp / 2) + Math.cos(p1) * Math.cos(p2) * Math.sin(dl / 2) * Math.sin(dl / 2);
    var m = 2 * 6371000 * Math.atan2(Math.sqrt(h), Math.sqrt(1 - h));
    var b = (Math.atan2(Math.sin(dl) * Math.cos(p2), Math.cos(p1) * Math.sin(p2) - Math.sin(p1) * Math.cos(p2) * Math.cos(dl)) / k + 360) % 360;
    return { m: m, b: b };
  }
  function fmtDist(m) { return m >= 10000 ? (m / 1000).toFixed(0) + ' km' : m >= 1000 ? (m / 1000).toFixed(1) + ' km' : Math.round(m) + ' m'; }
  function compass(b) { return ['N', 'NE', 'E', 'SE', 'S', 'SW', 'W', 'NW'][Math.round(b / 45) % 8]; }
  // the chats, as on the device: the open network first (receive only, an open lock), our network under its name
  // (a closed lock), then the personal chats
  function isChan(peer) { return peer === 'all' || peer === 'open'; }
  var LOCK_C = '<svg class="lk" viewBox="0 0 10 12" aria-hidden="true"><path d="M2.5 5V3.5a2.5 2.5 0 0 1 5 0V5" fill="none" stroke="currentColor" stroke-width="1.4"/><rect x="1" y="5" width="8" height="6.5" rx="1" fill="currentColor"/></svg>';
  var LOCK_O = '<svg class="lk" viewBox="0 0 10 12" aria-hidden="true"><path d="M2.5 5V3.5a2.5 2.5 0 0 1 5 0" fill="none" stroke="currentColor" stroke-width="1.4"/><rect x="1" y="5" width="8" height="6.5" rx="1" fill="currentColor"/></svg>';
  function chatName(peer, name) {                     // plain text
    return peer === 'open' ? t('openName') : name;
  }
  function chatTitle(peer, name) {                    // html: the lock in front of a channel
    return (peer === 'all' ? LOCK_C + ' ' : peer === 'open' ? LOCK_O + ' ' : '') + esc(chatName(peer, name));
  }

  function openChat(peer) {
    C.peer = peer || null; C.th = null; C.picking = false;
    var m = $('#main');
    m.innerHTML = '<div class="chatwrap' + (C.peer ? ' has-thread' : '') + '"><section class="convs" aria-label="' + esc(t('chatsL')) + '"><div class="convhead"><h1>' + esc(t('chat')) + '</h1><button class="btn" id="newc"><span>' + esc(t('newChat')) + '</span></button></div><div id="clist"></div></section>' +
      '<section class="thread" id="thread" aria-live="polite"></section></div>';
    $('#newc').addEventListener('click', pickNode);
    if (!C.nodes) api('/api/nodes').then(function (d) { C.nodes = d.nodes; if (C.th && C.th.peer === 'all') renderThread(); }).catch(function () { });
    loadChats(); if (C.peer) loadThread(true); else renderThread();
  }
  function loadChats() {
    return api('/api/chats').then(function (d) { C.list = d; renderConvs(); badge(d.unread); }).catch(function () { });
  }
  function badge(n) {
    var a = document.querySelector('nav.rail a[data-r=chat] .badge');
    if (a) { a.textContent = n ? String(n) : ''; a.style.display = n ? '' : 'none'; }
  }
  function renderConvs() {
    var box = $('#clist'); if (!box || !C.list) return;
    var now = C.list.now;
    if (!C.list.chats.length) { box.innerHTML = '<p class="empty">' + esc(t('noChats')) + '</p>'; return; }
    box.innerHTML = '<ul class="clist">' + C.list.chats.map(function (c) {
      var pv = c.kind === 1 ? '♪ ' + t('voiceMsg') + ' ' + (c.dur / 1000).toFixed(1) + ' s' : c.preview;
      return '<li><a href="#/chat/' + esc(c.peer) + '" class="conv' + (c.peer === C.peer ? ' on' : '') + (c.unread ? ' new' : '') + '">' +
        '<span class="cn">' + chatTitle(c.peer, c.name) + '</span><span class="ct">' + (c.ts && now ? esc(ago(now - c.ts)) : '') + '</span>' +
        '<span class="cp">' + (c.mine ? '<span class="na">' + esc(t('you')) + ': </span>' : '') + esc(pv || '') + '</span>' +
        (c.unread ? '<span class="cu">' + c.unread + '</span>' : '') + '</a></li>';
    }).join('') + '</ul>';
  }
  function loadThread(scroll, before) {
    if (!C.peer) return;
    var peer = C.peer;
    var q = '/api/chat?peer=' + encodeURIComponent(peer) + (before != null ? '&before=' + before : '');
    return api(q).then(function (d) {
      if (S.route !== 'chat' || C.peer !== peer || C.picking) return;          // the user moved on meanwhile
      var old = C.th && C.th.peer === d.peer ? C.th : null;
      if (old && before != null) d.msgs = d.msgs.concat(old.msgs.filter(function (m) { return m.i >= d.msgs.length + d.start; }));
      else if (old && old.start < d.start) {                                     // keep the older pages already loaded
        d.msgs = old.msgs.filter(function (m) { return m.i < d.start; }).concat(d.msgs); d.start = old.start;
      }
      C.th = d; renderThread(scroll, before != null);
      if (document.visibilityState === 'visible') api('/api/chat/read', { peer: d.peer }).then(function (r) { badge(r.unread); }).catch(function () { });
    }).catch(function (e) { var b = $('#thread'); if (b && e.message !== 'login' && C.peer === peer) b.innerHTML = '<p class="msg">' + esc(t('fail2') + e.message) + '</p>'; });
  }
  function bubble(m, isAll) {
    var cls = 'bub' + (m.mine ? ' mine' : '');
    var meta = esc(clock(m.ts)) + (m.mine ? ' <span class="st s' + m.st + '" title="' + esc(t('st' + m.st)) + '">' + ST_GLYPH[m.st] + '</span>'
      : (m.rssi != null ? ' · ' + m.rssi + ' dBm · SNR ' + m.snr + (m.hops != null ? ' \u00b7 ' + hopTxt(m.hops) : '') : ''));
    var who = isAll && !m.mine ? '<div class="who2">' + esc(nodeLabel(m.from)) + '</div>' : '';
    var body;
    if (m.kind === 1) {
      body = '<div class="voice"><button class="play" data-play="' + m.id + '" aria-label="' + esc(t('playDev')) + '">▶</button><span class="wave">' +
        (m.env || []).map(function (v) { return '<i style="height:' + (3 + v * 1.6).toFixed(0) + 'px"></i>'; }).join('') + '</span><span class="vd">' + (m.dur / 1000).toFixed(1) + ' s</span></div>' +
        (m.pkts && m.done < m.pkts ? '<div class="na">' + m.done + ' / ' + m.pkts + '</div>' : '');
    } else {
      var pt = parsePt(m.text), sos = /^⚠ SOS|^SOS\b/.test(m.text || '');
      if (pt) {
        var dd = distTo(pt.la, pt.lo);
        body = '<div class="pt"><b>◎ POINT</b><span class="coords">' + fmtLL(pt.la, pt.lo) + '</span>' + (dd ? '<span class="na">' + fmtDist(dd.m) + ' · ' + Math.round(dd.b) + '° ' + compass(dd.b) + '</span>' : '') +
          '<button class="linkbtn" data-copy="' + pt.la.toFixed(5) + ', ' + pt.lo.toFixed(5) + '">' + esc(t('copy')) + '</button></div>';
      } else body = '<div class="tx">' + esc(m.text) + '</div>';
      if (sos) cls += ' sos';
    }
    return '<div class="' + cls + '">' + who + body + '<div class="meta">' + meta + '</div></div>';
  }
  function nodeLabel(id) {
    if (C.nodes) for (var i = 0; i < C.nodes.length; i++) if (C.nodes[i].id === id) return C.nodes[i].name;
    return id;
  }
  function threadSub(d) {
    if (d.peer === 'open') return t('openSub');
    if (d.peer === 'all') return C.list ? t(C.list.founder ? 'netMade' : 'netJoined') : '';
    return (d.heardAgo != null ? t('heard') + ' ' + ago(d.heardAgo) + ' ' + t('agoW') + (d.rssi != null ? ' · ' + d.rssi + ' dBm' : '') : t('notHeard'));
  }
  function msgsHtml(d) {
    return (d.start > 0 ? '<button class="btn quiet older" id="older"><span>' + esc(t('older')) + '</span></button>' : '') +
      (d.msgs.length ? d.msgs.map(function (m) { return bubble(m, isChan(d.peer)); }).join('') : '<p class="empty">' + esc(t('noMsgs')) + '</p>');
  }
  function bindMsgs(box, d) {
    var ol = $('#older'); if (ol) ol.addEventListener('click', function () { loadThread(false, d.start); });
    box.querySelectorAll('[data-play]').forEach(function (b) {
      b.addEventListener('click', function () { api('/api/voice/play', { id: +b.getAttribute('data-play') }).then(function () { toast(t('playing')); }).catch(function (e) { toast(t('fail2') + e.message); }); });
    });
    box.querySelectorAll('[data-copy]').forEach(function (b) {
      b.addEventListener('click', function () {
        var v = b.getAttribute('data-copy');
        try { navigator.clipboard.writeText(v).then(function () { toast(t('copied') + ' ' + v); }, function () { toast(v); }); } catch (x) { toast(v); }
      });
    });
  }
  // the thread: header + messages + composer are built once per conversation;
  // later updates only replace the messages, so typing is never interrupted
  function renderThread(scroll, keepTop) {
    var box = $('#thread'); if (!box || C.picking) return;
    if (!C.peer) { box.innerHTML = '<div class="empty big">' + esc(t('pickChat')) + '</div>'; box.removeAttribute('data-peer'); return; }
    var d = C.th;
    if (!d || d.peer !== C.peer) { box.innerHTML = '<p class="na" style="padding:18px">…</p>'; box.removeAttribute('data-peer'); return; }
    var list = $('#msgs');
    if (box.getAttribute('data-peer') !== d.peer || !list) {
      box.setAttribute('data-peer', d.peer);
      var ro = d.peer === 'open';                       // the open network: receive only (no composer)
      box.innerHTML = '<div class="thead"><a href="#/chat" class="back" id="tback" aria-label="' + esc(t('back')) + '">◀</a><div><b>' + chatTitle(d.peer, d.name) + '</b><span id="tsub"></span></div>' +
        (!isChan(d.peer) ? '<a class="btn quiet" href="#/nodes/' + esc(d.peer) + '"><span>' + esc(t('nodeCard')) + '</span></a>' : '') +
        '<button class="btn quiet" id="cdel"><span>' + esc(t(isChan(d.peer) ? 'clearHist' : 'delChat')) + '</span></button></div>' +
        '<div class="msgs" id="msgs"></div>' +
        (ro ? '' : '<form class="composer" id="cform"><textarea id="ctext" rows="1" maxlength="400" placeholder="' + esc(t('typeMsg')) + '" aria-label="' + esc(t('typeMsg')) + '"></textarea>' +
        '<span class="bytes" id="cbytes"></span><button class="btn solid" id="csend"><span>' + esc(t('send')) + '</span></button></form>');
      if (!ro) bindComposer(d.peer, d.maxBytes);
      var peerD = d.peer;
      twoTap($('#cdel'), t('delAgain'), function () {     // a personal chat goes away; a channel stays, emptied (as on the device)
        api('/api/chat/delete', { peer: peerD }).then(function () {
          loadChats();
          if (isChan(peerD)) { C.th = null; box.removeAttribute('data-peer'); loadThread(true); } else goHash('#/chat');
        }).catch(function (e) { toast(t('fail2') + e.message); });
      });
      list = $('#msgs'); scroll = true;
      if (!ro && window.matchMedia('(min-width: 821px)').matches) $('#ctext').focus({ preventScroll: true });
    }
    $('#tsub').textContent = (!isChan(d.peer) ? d.peer + ' · ' : '') + threadSub(d);
    var atBottom = list.scrollHeight - list.scrollTop - list.clientHeight < 40, oldH = list.scrollHeight, oldTop = list.scrollTop;
    list.innerHTML = msgsHtml(d);
    if (keepTop) list.scrollTop = list.scrollHeight - oldH + oldTop;
    else if (scroll || atBottom) list.scrollTop = list.scrollHeight;
    else list.scrollTop = oldTop;
    bindMsgs(list, d);
  }
  function bindComposer(peer, maxB) {
    var ta = $('#ctext');
    var upd = function () {
      var n = u8len(ta.value.trim()), over = n > maxB;
      $('#cbytes').textContent = n + ' / ' + maxB + ' B'; $('#cbytes').className = 'bytes' + (over ? ' over' : '');
      $('#csend').disabled = !n || over || C.busy;
      ta.style.height = 'auto'; ta.style.height = Math.min(140, ta.scrollHeight) + 'px';
    };
    ta.addEventListener('input', upd); upd();
    ta.addEventListener('keydown', function (e) { if (e.key === 'Enter' && !e.shiftKey && !e.isComposing) { e.preventDefault(); $('#cform').requestSubmit(); } });
    $('#cform').addEventListener('submit', function (e) {
      e.preventDefault();
      var txt = ta.value.trim(); if (!txt || u8len(txt) > maxB || C.busy) return;
      C.busy = true; upd();
      api('/api/chat/send', { peer: peer, text: txt }).then(function () { ta.value = ''; C.busy = false; upd(); loadThread(true); loadChats(); })
        .catch(function (er) { C.busy = false; upd(); toast(t('fail2') + er.message); });
    });
  }
  function goHash(h) { if (location.hash === h) route(); else location.hash = h; }
  function pickNode() {
    C.picking = true;
    var box = $('#thread'); if (!box) return;
    box.removeAttribute('data-peer');
    $('.chatwrap').classList.add('has-thread');
    box.innerHTML = '<div class="thead"><a href="#/chat" class="back" data-go="#/chat">◀</a><div><b>' + esc(t('newChat')) + '</b><span>' + esc(t('pickH')) + '</span></div></div><div class="msgs" id="pick"><p class="na">…</p></div>';
    var bindGo = function (root) {
      root.querySelectorAll('[data-go]').forEach(function (a) { a.addEventListener('click', function (e) { e.preventDefault(); C.picking = false; goHash(a.getAttribute('data-go')); }); });
    };
    bindGo(box);
    api('/api/nodes').then(function (d) {
      C.nodes = d.nodes;
      var p = $('#pick'); if (!p || !C.picking) return;
      var arr = d.nodes.slice().sort(function (a, b) { return a.age - b.age; });
      var net = C.list && C.list.chats.filter(function (c) { return c.peer === 'all'; })[0];
      p.innerHTML = '<a class="conv pickrow" href="#/chat/all" data-go="#/chat/all"><span class="cn">' + chatTitle('all', net ? net.name : 'SICH') + '</span><span class="cp">' + esc(t('allSub')) + '</span></a>' + (arr.length ? arr.map(function (n) {
        return '<a class="conv pickrow" href="#/chat/' + esc(n.id) + '" data-go="#/chat/' + esc(n.id) + '"><span class="cn">' + esc(n.name) + '</span><span class="ct">' + esc(ago(n.age)) + '</span><span class="cp">' + esc(n.id) + ' · ' + n.rssi + ' dBm' + (n.hops != null ? ' · ' + hopTxt(n.hops) : '') + '</span></a>';
      }).join('') : '<p class="empty">' + esc(t('noNodes')) + '</p>');
      bindGo(p);
    });
  }
  function onChatEvent(m) {
    badge(m.unread);
    if (S.route === 'chat' && m.rev !== C.rev) { C.rev = m.rev; loadChats(); if (C.peer && !C.picking) loadThread(false); }
  }

  // ------------------------------------------------------------------ ORLYK (S3): the anonymous chat over the internet
  // the device's MENU > ORLYK: contacts, an invite code + QR, adding by code, the safety number, the conversation.
  // /api/orlyk (state, contacts, pairing), /api/orlyk/msgs?id=, POST /api/orlyk/<set|invite|join|cancel|verify|rename|remove|read|send>
  var O = { d: null, sel: null, view: null, th: null, rev: -1, busy: false, t: 0, at: 0, joinCode: '' };
  var O_ST = ['⧗', '✓', '✓✓', '✕'];
  function openOrlyk(arg) {
    O.view = null; O.sel = null; O.th = null; O.waited = false;
    if (arg === 'invite' || arg === 'join' || arg === 'settings') O.view = arg;
    else if (arg && /^\d+$/.test(arg)) O.sel = +arg;
    $('#main').innerHTML = '<div class="chatwrap orlyk' + (O.view || O.sel ? ' has-thread' : '') + '"><section class="convs" aria-label="' + esc(t('orlContacts')) + '">' +
      '<div class="convhead"><h1>' + esc(t('orlyk')) + '</h1><span class="olink" id="olink"></span></div>' +
      '<div class="oacts"><a class="btn" href="#/orlyk/invite"><span>' + esc(t('orlInvite')) + '</span></a><a class="btn" href="#/orlyk/join"><span>' + esc(t('orlJoin')) + '</span></a></div>' +
      '<div id="olist" class="olist"></div><a class="conv oset" href="#/orlyk/settings"><span class="cn">⚙ ' + esc(t('orlSettings')) + '</span><span class="cp" id="osetp"></span></a></section>' +
      '<section class="thread" id="othread" aria-live="polite"></section></div>';
    loadOrlyk(true);
    clearInterval(O.t); O.t = every(3000, 'orlyk', function () { loadOrlyk(false); });
  }
  function loadOrlyk(first) {
    return api('/api/orlyk').then(function (d) {
      if (S.route !== 'orlyk') return;
      O.d = d; O.at = Date.now(); O.rev = d.rev;
      // a pairing that finished while this page waited for it: on to the safety number of the new contact
      var ps = d.pair && d.pair.state;
      if (ps === 'invite_wait' || ps === 'invite_reply' || ps === 'join_wait') O.waited = true;
      if ((O.view === 'invite' || O.view === 'join') && O.waited && ps === 'done' && (d.contacts || []).some(function (c) { return c.id === d.pair.contact; })) { goHash('#/orlyk/' + d.pair.contact); return; }
      orlBadge(d.unread);
      if (O.sel && !(d.contacts || []).some(function (c) { return c.id === O.sel; })) { goHash('#/orlyk'); return; }   // deleted (here or on the device)
      renderOrlList();
      if (O.sel) loadOrlMsgs(first); else renderOrlRight(first);
    }).catch(function (e) { var b = $('#othread'); if (b && e.message !== 'login') b.innerHTML = '<p class="msg">' + esc(t('fail2') + e.message) + '</p>'; });
  }
  function orlBadge(n) {
    var a = document.querySelector('nav.rail a[data-r=orlyk] .badge');
    if (a) { a.textContent = n ? String(n) : ''; a.style.display = n ? '' : 'none'; }
  }
  function orlLinkTxt(d) {
    if (!d.ready) return t('orlNoMem');
    return { off: t('orlOff'), no_wifi: t('orlNoWifi'), no_store: t('orlNoStore'), connecting: t('orlConnecting'), online: t('orlOnline'), online_phone: t('orlOnlinePhone'), error: t('orlError') }[d.link] || d.link;
  }
  function renderOrlList() {
    var d = O.d, box = $('#olist'); if (!box || !d) return;
    var l = $('#olink'); l.textContent = orlLinkTxt(d); l.className = 'olink ' + (d.link === 'online' || d.link === 'online_phone' ? 'on' : d.link === 'error' || d.link === 'no_store' ? 'bad' : '');
    $('#osetp').textContent = (d.on ? t('orlIsOn') : t('orlIsOff')) + ' · ' + t('orlEvery') + ' ' + d.pace + ' s';
    var now = d.now;
    var cs = d.contacts || [];
    if (!cs.length) { box.innerHTML = '<p class="empty">' + esc(t('orlNoContacts')) + '</p>'; return; }
    box.innerHTML = '<ul class="clist">' + cs.map(function (c) {
      var name = c.name || t('orlContact') + ' ' + c.id;
      var pv = !c.verified ? '<span class="owarn">! ' + esc(t('orlCheck')) + '</span>' : c.preview != null ? (c.mine ? '<span class="na">' + esc(t('you')) + ': </span>' : '') + esc(c.preview) : '';
      return '<li><a href="#/orlyk/' + c.id + '" class="conv' + (c.id === O.sel ? ' on' : '') + (c.unread ? ' new' : '') + '">' +
        '<span class="cn">' + esc(name) + '</span><span class="ct">' + (c.ts && now ? esc(ago(now - c.ts)) : '') + '</span>' +
        '<span class="cp">' + pv + '</span>' + (c.unread ? '<span class="cu">' + c.unread + '</span>' : '') + '</a></li>';
    }).join('') + '</ul>';
  }
  function orlLeft(p) { var s = Math.max(0, (p.left || 0) - Math.floor((Date.now() - O.at) / 1000)); return Math.floor(s / 60) + ':' + ('0' + s % 60).slice(-2); }
  function qrSvg(rows) {
    var n = rows.length, q = 4, w = n + 2 * q, r = '';
    rows.forEach(function (row, y) { for (var x = 0; x < row.length; x++) if (row[x] === '1') r += 'M' + (x + q) + ' ' + (y + q) + 'h1v1h-1z'; });
    return '<svg class="oqr" viewBox="0 0 ' + w + ' ' + w + '" shape-rendering="crispEdges" role="img" aria-label="QR"><rect width="' + w + '" height="' + w + '" fill="#d2ffb0"/><path d="' + r + '" fill="#081008"/></svg>';
  }
  function orlHead(title, sub, extra) {
    return '<div class="thead"><a href="#/orlyk" class="back" aria-label="' + esc(t('back')) + '">◀</a><div><b>' + esc(title) + '</b><span id="otsub">' + esc(sub || '') + '</span></div>' + (extra || '') + '</div>';
  }
  function orlWait(d) {                                       // what is happening with the link while a pairing waits
    if (!d.on || d.link === 'off') return t('orlOff');
    if (d.link === 'no_wifi') return t('orlWaitWifi');
    if (d.link === 'error' || d.link === 'no_store') return d.linkError || orlLinkTxt(d);
    return d.pair.state === 'invite_wait' ? t('orlWaitThem') : d.pair.state === 'join_wait' ? t('orlWaitJoin') : t('orlFinishing');
  }
  // the right side when no contact is open: welcome, invite, join, settings
  function renderOrlRight(first) {
    var box = $('#othread'), d = O.d; if (!box || !d) return;
    var p = d.pair || { state: 'none' };
    if (!d.ready) { box.innerHTML = '<div class="empty big">' + esc(t('orlNoMemL')) + '</div>'; return; }
    if (O.view === 'invite') {
      var waiting = p.state === 'invite_wait' || p.state === 'invite_reply';
      if (!waiting && first && !O.busy) { O.busy = true; api('/api/orlyk/invite', {}).then(function () { O.busy = false; loadOrlyk(false); }).catch(function (e) { O.busy = false; toast(t('fail2') + e.message); goHash('#/orlyk'); }); box.innerHTML = orlHead(t('orlInviteH'), '…'); return; }
      if (!waiting) {
        box.innerHTML = orlHead(t('orlInviteH'), '') + '<div class="opanel"><p class="obig">' + esc(t('orlNobody')) + '</p><p class="na">' + esc(t('orlCodeGone')) + '</p><button class="btn solid" id="onew"><span>' + esc(t('orlNewCode')) + '</span></button></div>';
        $('#onew').addEventListener('click', function () { api('/api/orlyk/invite', {}).then(function () { loadOrlyk(false); }).catch(function (e) { toast(t('fail2') + e.message); }); });
        return;
      }
      box.innerHTML = orlHead(t('orlInviteH'), t('orlValid') + ' ' + orlLeft(p)) +
        '<div class="opanel oinv"><div><p class="na">' + esc(t('orlTellCode')) + '</p><p class="ocode">' + esc(p.code) + '</p>' +
        '<p class="na">' + esc(t('orlTheyDo')) + '</p><p class="ostat">' + esc(orlWait(d)) + '</p>' +
        '<button class="btn quiet" id="ocan"><span>' + esc(t('cancel')) + '</span></button></div>' + (p.qr ? qrSvg(p.qr) : '') + '</div>';
      $('#ocan').addEventListener('click', function () { api('/api/orlyk/cancel', {}).then(function () { goHash('#/orlyk'); }).catch(function () { }); });
      return;
    }
    if (O.view === 'join') {
      if (first) O.joinSent = false;
      if (p.state === 'join_wait') {
        box.innerHTML = orlHead(t('orlJoinH'), t('orlValid') + ' ' + orlLeft(p)) + '<div class="opanel"><p class="obig">' + esc(t('orlCodeSent')) + '</p><p class="ostat">' + esc(orlWait(d)) + '</p>' +
          '<button class="btn quiet" id="ocan"><span>' + esc(t('cancel')) + '</span></button></div>';
        $('#ocan').addEventListener('click', function () { api('/api/orlyk/cancel', {}).then(function () { goHash('#/orlyk'); }).catch(function () { }); });
        return;
      }
      if ($('#ojoin')) return;                                   // being typed: leave it alone
      box.innerHTML = orlHead(t('orlJoinH'), t('orlJoinSub')) + '<form class="opanel" id="ojoin"><label for="ocode">' + esc(t('orlTheirCode')) + '</label>' +
        '<input id="ocode" class="field ocodein" autocomplete="off" autocapitalize="characters" spellcheck="false" maxlength="14" placeholder="XXXX-XXXX-XXXX" value="' + esc(O.joinCode) + '">' +
        (p.state === 'failed' && O.joinSent ? '<p class="owarn">' + esc(t('orlNoAnswer')) + '</p>' : '') +
        '<button class="btn solid" id="ogo" disabled><span>' + esc(t('orlConnect')) + '</span></button><p class="na">' + esc(t('orlJoinNote')) + '</p></form>';
      var inp = $('#ocode'), go = $('#ogo');
      var fmt = function () {
        var v = inp.value.toUpperCase().replace(/O/g, '0').replace(/[IL]/g, '1').replace(/[^0-9A-HJKMNP-TV-Z]/g, '').slice(0, 12);
        O.joinCode = v.replace(/(.{4})(?=.)/g, '$1-'); inp.value = O.joinCode; go.disabled = v.length !== 12;
      };
      inp.addEventListener('input', fmt); fmt(); inp.focus();
      $('#ojoin').addEventListener('submit', function (e) {
        e.preventDefault(); if (go.disabled) return; go.disabled = true;
        api('/api/orlyk/join', { code: O.joinCode }).then(function () { O.joinCode = ''; O.joinSent = true; box.innerHTML = ''; loadOrlyk(false); })
          .catch(function (er) { go.disabled = false; toast(t('fail2') + er.message); });
      });
      return;
    }
    if (O.view === 'settings') {
      if ($('#oform') && !first) { renderOrlSetState(); return; }
      box.innerHTML = orlHead(t('orlSettings'), '') + '<form class="opanel oset" id="oform">' +
        '<div class="orow"><span>' + esc(t('orlyk')) + '</span><label class="sw"><input type="checkbox" id="oon"' + (d.on ? ' checked' : '') + '><span></span></label><span class="na" id="ost"></span></div>' +
        '<div class="orow"><span>' + esc(t('orlPace')) + '</span><div class="seg" id="opace">' + [5, 15, 30].map(function (s) { return '<button type="button" data-p="' + s + '" aria-pressed="' + (d.pace === s) + '">' + s + ' s</button>'; }).join('') + '</div></div>' +
        '<p class="na">' + esc(t('orlPaceNote')) + '</p>' +
        '<div class="orow"><label for="orel">' + esc(t('orlServer')) + '</label><input id="orel" class="field" value="' + esc(d.relay) + '" spellcheck="false"><button class="btn" id="orelb"><span>' + esc(t('save')) + '</span></button></div>' +
        '<p class="na">' + esc(t('orlServerNote')) + '</p></form>';
      renderOrlSetState();
      $('#oon').addEventListener('change', function (e) { api('/api/orlyk/set', { on: e.target.checked }).then(function () { loadOrlyk(false); }).catch(function (er) { toast(t('fail2') + er.message); }); });
      box.querySelectorAll('[data-p]').forEach(function (b) { b.addEventListener('click', function () {
        api('/api/orlyk/set', { pace: +b.getAttribute('data-p') }).then(function () { box.querySelectorAll('[data-p]').forEach(function (x) { x.setAttribute('aria-pressed', x === b); }); loadOrlyk(false); }).catch(function (er) { toast(t('fail2') + er.message); });
      }); });
      $('#oform').addEventListener('submit', function (e) { e.preventDefault();
        api('/api/orlyk/set', { relay: $('#orel').value.trim() }).then(function () { toast(t('saved')); loadOrlyk(false); }).catch(function (er) { toast(t('fail2') + er.message); });
      });
      return;
    }
    box.innerHTML = '<div class="opanel owelcome"><p class="obig">' + esc(t('orlyk')) + '</p><p>' + esc(t('orlAbout')) + '</p><p class="na">' + esc(t('orlAbout2')) + '</p>' +
      (d.on ? '' : '<button class="btn solid" id="oonb"><span>' + esc(t('orlTurnOn')) + '</span></button>') + '</div>';
    var ob = $('#oonb'); if (ob) ob.addEventListener('click', function () { api('/api/orlyk/set', { on: true }).then(function () { loadOrlyk(false); }).catch(function (e) { toast(t('fail2') + e.message); }); });
  }
  function renderOrlSetState() {
    var d = O.d, s = $('#ost'); if (!s) return;
    s.textContent = orlLinkTxt(d) + (d.linkError && (d.link === 'error' || d.link === 'no_store') ? ' · ' + d.linkError : '');
  }
  // one contact: the safety number (not checked yet, or asked for), else the conversation
  function loadOrlMsgs(first) {
    var id = O.sel;
    return api('/api/orlyk/msgs?id=' + id).then(function (d) {
      if (S.route !== 'orlyk' || O.sel !== id) return;
      var unread = (O.d.contacts || []).some(function (c) { return c.id === id && c.unread; });
      O.th = d; renderOrlThread(first);
      if (unread && document.visibilityState === 'visible' && d.verified) api('/api/orlyk/read', { id: id }).then(function () { loadOrlyk(false); }).catch(function () { });
    }).catch(function (e) { var b = $('#othread'); if (b && e.message !== 'login') { b.innerHTML = orlHead('', '') + '<p class="msg">' + esc(t('fail2') + e.message) + '</p>'; } });
  }
  function orlName(d) { return d.name || t('orlContact') + ' ' + d.id; }
  function renderOrlVerify(d) {
    var box = $('#othread');
    var g = d.sas.split(' ');
    box.setAttribute('data-c', 'v' + d.id);
    box.innerHTML = orlHead(t('orlSafety'), orlName(d)) + '<form class="opanel" id="over"><p>' + esc(t('orlSameQ')) + '</p>' +
      '<p class="osas">' + g.map(function (x) { return '<span>' + esc(x) + '</span>'; }).join('') + '</p><p class="na">' + esc(t('orlSameHow')) + '</p>' +
      '<label for="oname">' + esc(t('orlName')) + '</label><input id="oname" class="field" maxlength="23" value="' + esc(d.name) + '" placeholder="' + esc(t('orlNameP')) + '">' +
      '<div class="oacts2"><button class="btn solid" id="osame"><span>' + esc(d.verified ? t('orlSave') : t('orlSame')) + '</span></button>' +
      '<button type="button" class="btn quiet" id="odiff"><span>' + esc(t('orlDiff')) + '</span></button>' +
      (d.verified ? '<button type="button" class="btn quiet" id="oback"><span>' + esc(t('orlToChat')) + '</span></button>' : '') + '</div>' +
      '<p class="na">' + esc(d.verified ? t('orlChecked') : t('orlDiffNote')) + '</p></form>';
    if (d.verified) {                                         // asked from the conversation: back to it
      var toChat = function (e) { e.preventDefault(); O.view = null; box.removeAttribute('data-c'); renderOrlThread(true); };
      $('#othread .back').addEventListener('click', toChat); $('#oback').addEventListener('click', toChat);
    }
    $('#over').addEventListener('submit', function (e) {
      e.preventDefault();
      var nm = $('#oname').value.trim();
      if (u8len(nm) > 23) { toast(t('orlNameLong')); return; }
      api('/api/orlyk/verify', { id: d.id, name: nm }).then(function () { O.th = null; O.view = null; box.removeAttribute('data-c'); loadOrlyk(true); }).catch(function (er) { toast(t('fail2') + er.message); });
    });
    twoTap($('#odiff'), t('orlDelAgain'), function () { api('/api/orlyk/remove', { id: d.id }).then(function () { toast(t('orlDeleted')); goHash('#/orlyk'); }).catch(function (er) { toast(t('fail2') + er.message); }); });
  }
  function renderOrlThread(first) {
    var box = $('#othread'), d = O.th; if (!box || !d) return;
    if (!d.verified || O.view === 'safety') { if (box.getAttribute('data-c') !== 'v' + d.id || first) renderOrlVerify(d); return; }
    var list = $('#omsgs'), scroll = false;
    if (box.getAttribute('data-c') !== 't' + d.id || !list) {
      box.setAttribute('data-c', 't' + d.id);
      box.innerHTML = orlHead(orlName(d), '', '<button class="btn quiet" id="osafe"><span>' + esc(t('orlSafety')) + '</span></button><button class="btn quiet" id="odel"><span>' + esc(t('orlDelete')) + '</span></button>') +
        '<div class="msgs" id="omsgs"></div>' +
        '<form class="composer" id="oform2"><textarea id="otext" rows="1" placeholder="' + esc(t('typeMsg')) + '" aria-label="' + esc(t('typeMsg')) + '"></textarea>' +
        '<span class="bytes" id="obytes"></span><button class="btn solid" id="osend"><span>' + esc(t('send')) + '</span></button></form>';
      $('#osafe').addEventListener('click', function () { O.view = 'safety'; renderOrlVerify(d); });
      twoTap($('#odel'), t('orlDelAgain'), function () { api('/api/orlyk/remove', { id: d.id }).then(function () { toast(t('orlDeleted')); goHash('#/orlyk'); }).catch(function (er) { toast(t('fail2') + er.message); }); });
      bindOrlComposer(d.id, d.maxBytes);
      list = $('#omsgs'); scroll = true;
      if (window.matchMedia('(min-width: 821px)').matches) $('#otext').focus({ preventScroll: true });
    }
    $('#otsub').textContent = (d.heard && O.d && O.d.now ? t('heard') + ' ' + ago(O.d.now - d.heard) + ' ' + t('agoW') + ' · ' : '') + t('orlE2E');
    var atBottom = list.scrollHeight - list.scrollTop - list.clientHeight < 40, oldTop = list.scrollTop;
    list.innerHTML = d.msgs.length ? d.msgs.map(function (m) {
      var meta = esc(clock(m.ts)) + (m.mine ? ' <span class="st" title="' + esc(t('orlSt' + m.st)) + '">' + O_ST[m.st] + '</span>' : '');
      return '<div class="bub' + (m.mine ? ' mine' : '') + (m.mine && m.st === 3 ? ' ofail' : '') + '"><div class="tx">' + esc(m.text) + '</div><div class="meta">' + meta + '</div></div>';
    }).join('') : '<p class="empty">' + esc(t('orlNoMsgs')) + '</p>';
    if (scroll || first || atBottom) list.scrollTop = list.scrollHeight; else list.scrollTop = oldTop;
  }
  function bindOrlComposer(id, maxB) {
    var ta = $('#otext');
    var upd = function () {
      var n = u8len(ta.value.trim()), over = n > maxB;
      $('#obytes').textContent = n + ' / ' + maxB + ' B'; $('#obytes').className = 'bytes' + (over ? ' over' : '');
      $('#osend').disabled = !n || over || O.busy;
      ta.style.height = 'auto'; ta.style.height = Math.min(140, ta.scrollHeight) + 'px';
    };
    ta.addEventListener('input', upd); upd();
    ta.addEventListener('keydown', function (e) { if (e.key === 'Enter' && !e.shiftKey && !e.isComposing) { e.preventDefault(); $('#oform2').requestSubmit(); } });
    $('#oform2').addEventListener('submit', function (e) {
      e.preventDefault();
      var txt = ta.value.trim(); if (!txt || u8len(txt) > maxB || O.busy) return;
      O.busy = true; upd();
      api('/api/orlyk/send', { id: id, text: txt }).then(function () { ta.value = ''; O.busy = false; upd(); loadOrlyk(false); })
        .catch(function (er) { O.busy = false; upd(); toast(t('fail2') + er.message); });
    });
  }
  function onOrlykStatus(o) {
    if (!o) return;
    orlBadge(o.unread);
    if (S.route === 'orlyk' && o.rev !== O.rev && !O.busy) loadOrlyk(false);
  }

  // ------------------------------------------------------------------ NODES
  var N = { d: null, sort: 'age', dir: 1, q: '', sel: null, det: null, ping: null, pingT: 0, t: 0 };
  function openNodes(sel) {
    N.sel = sel || null; N.det = null;
    $('#main').innerHTML = head('nodes', 'nodesSub') + '<div class="nodesgrid' + (N.sel ? ' has-det' : '') + '"><div>' +
      '<div class="ntools"><input class="field" id="nq" type="search" placeholder="' + esc(t('nq')) + '" value="' + esc(N.q) + '" aria-label="' + esc(t('nq')) + '"><span class="na" id="ncount"></span></div>' +
      '<div id="ntab"></div></div><aside id="ndet"></aside></div>';
    $('#nq').addEventListener('input', function (e) { N.q = e.target.value.toLowerCase(); renderNodes(); });
    loadNodes(); if (N.sel) loadNode();
    if (N.ping && N.ping.mine && (N.ping.state === 'sending' || N.ping.state === 'waiting')) pollPing();   // came back while it runs
    clearInterval(N.t); N.t = setInterval(function () { if (S.route !== 'nodes') { clearInterval(N.t); return; } loadNodes(); if (N.sel) loadNode(); }, 4000);
  }
  function loadNodes() { return api('/api/nodes').then(function (d) { N.d = d; C.nodes = d.nodes; renderNodes(); }).catch(function () { }); }
  function sigBars(r) { var b = r > -80 ? 4 : r > -90 ? 3 : r > -100 ? 2 : 1, h = ''; for (var i = 0; i < 4; i++) h += '<i class="' + (i < b ? 'on' : '') + '" style="height:' + (4 + i * 3) + 'px"></i>'; return '<span class="bars">' + h + '</span>'; }
  function battTxt(n) { return n.batt == null ? '<span class="na">–</span>' : n.batt > 100 ? 'USB' : n.batt + '%'; }
  function renderNodes() {
    var box = $('#ntab'); if (!box || !N.d) return;
    var arr = N.d.nodes.filter(function (n) { return !N.q || (n.name + ' ' + n.id + ' ' + (n.short || '')).toLowerCase().indexOf(N.q) >= 0; });
    var key = { name: function (n) { return n.name.toLowerCase(); }, age: function (n) { return n.age; }, rssi: function (n) { return -n.rssi; }, hops: function (n) { return n.hops == null ? 99 : n.hops; },
      dist: function (n) { return n.dist == null ? 1e12 : n.dist; }, batt: function (n) { return n.batt == null ? 999 : n.batt; } }[N.sort];
    arr.sort(function (a, b) { var x = key(a), y = key(b); return (x < y ? -1 : x > y ? 1 : 0) * N.dir; });
    $('#ncount').textContent = arr.length + ' / ' + N.d.nodes.length + ' · ' + N.d.heard15 + ' ' + t('in15');
    var th = function (k, l) { return '<th scope="col"><button data-sort="' + k + '" aria-sort="' + (N.sort === k ? (N.dir > 0 ? 'ascending' : 'descending') : 'none') + '">' + esc(l) + (N.sort === k ? (N.dir > 0 ? ' ▲' : ' ▼') : '') + '</button></th>'; };
    if (!arr.length) { box.innerHTML = cc('sect', '<p class="empty">' + esc(N.d.nodes.length ? t('noMatch') : t('noNodes')) + '</p>'); return; }
    box.innerHTML = cc('sect', '<table class="ntable"><thead><tr>' + th('name', t('nameCol')) + th('age', t('heardCol')) + th('rssi', t('sigCol')) + th('hops', t('hopsCol')) + th('dist', t('distCol')) + th('batt', t('battCol')) + '</tr></thead><tbody>' +
      arr.map(function (n) {
        var fresh = n.age < 900;
        return '<tr data-id="' + esc(n.id) + '" class="' + (n.id === N.sel ? 'on' : '') + (fresh ? '' : ' stale') + '" tabindex="0"><td><b>' + esc(n.name) + '</b>' + (n.unread ? ' <span class="cu">' + n.unread + '</span>' : '') + '<span class="sub">' + esc(n.id) + (n.short ? ' · ' + esc(n.short) : '') + '</span></td>' +
          '<td>' + esc(ago(n.age)) + '</td><td>' + sigBars(n.rssi) + ' ' + n.rssi + '<span class="sub">SNR ' + n.snr + '</span></td><td>' + (n.hops == null ? '<span class="na">?</span>' : n.hops === 0 ? esc(t('direct')) : n.hops) + '</td>' +
          '<td>' + (n.dist != null ? fmtDist(n.dist) + '<span class="sub"><i class="arr" style="transform:rotate(' + n.brg + 'deg)">↑</i> ' + n.brg + '° ' + compass(n.brg) + '</span>' : '<span class="na">' + esc(n.lat != null ? t('noOwnPos') : t('noPos')) + '</span>') + '</td>' +
          '<td>' + battTxt(n) + '</td></tr>';
      }).join('') + '</tbody></table>');
    box.querySelectorAll('[data-sort]').forEach(function (b) { b.addEventListener('click', function () { var k = b.getAttribute('data-sort'); if (N.sort === k) N.dir = -N.dir; else { N.sort = k; N.dir = 1; } renderNodes(); }); });
    box.querySelectorAll('tr[data-id]').forEach(function (r) {
      var go = function () { location.hash = '#/nodes/' + r.getAttribute('data-id'); };
      r.addEventListener('click', go); r.addEventListener('keydown', function (e) { if (e.key === 'Enter') go(); });
    });
  }
  function loadNode() {
    if (!N.sel) return;
    api('/api/node?id=' + encodeURIComponent(N.sel)).then(function (d) { N.det = d; renderNode(); })
      .catch(function (e) { var b = $('#ndet'); if (b && e.message !== 'login') b.innerHTML = cc('sect', '<p class="msg">' + esc(e.message) + '</p>'); });
  }
  function histSvg(h) {
    if (!h || h.length < 2) return '<p class="na">' + esc(t('fewPkts')) + '</p>';
    var W = 300, H = 70, lo = -130, hi = -40, n = h.length, maxAge = h[0][1] || 1;
    var x = function (i) { return (n === 1 ? W : (i * W / (n - 1))).toFixed(1); }, y = function (v) { return (H - 4 - (Math.max(lo, Math.min(hi, v)) - lo) / (hi - lo) * (H - 8)).toFixed(1); };
    return '<svg class="hist" viewBox="0 0 ' + W + ' ' + H + '" preserveAspectRatio="none" aria-hidden="true"><rect width="' + W + '" height="' + H + '" fill="rgba(143,227,136,.04)"/>' +
      '<polyline fill="none" stroke="#8fe388" stroke-width="1.6" vector-effect="non-scaling-stroke" points="' + h.map(function (p, i) { return x(i) + ',' + y(p[0]); }).join(' ') + '"/>' +
      h.map(function (p, i) { return '<circle cx="' + x(i) + '" cy="' + y(p[0]) + '" r="2" fill="#d2ffb0"/>'; }).join('') + '</svg>' +
      '<div class="sub2"><span>' + esc(ago(maxAge)) + ' ' + esc(t('agoW')) + '</span><span>' + esc(t('now2')) + '</span></div>';
  }
  function renderNode() {
    var box = $('#ndet'), d = N.det; if (!box || !d) return;
    var n = d.node;
    var pos = n.lat != null ? kv([[t('pos'), '<span class="coords">' + fmtLL(n.lat, n.lon) + '</span>'], [t('alt'), n.alt + ' m'], [t('posAge'), ago(n.posAge) + ' ' + t('agoW')]].concat(n.dist != null ? [[t('distCol'), fmtDist(n.dist) + ' · ' + n.brg + '° ' + compass(n.brg)]] : []))
      : '<p class="na">' + esc(t('noPos')) + '</p>';
    var p = N.ping, pingHtml = '';
    if (p && p.mine && p.to === n.id) {
      if (p.state === 'sending' || p.state === 'waiting') pingHtml = '<p class="msg">' + esc(t('pinging')) + '</p>';
      else if (p.state === 'answered') pingHtml = '<div class="route"><span>' + esc(t('you')) + '</span>' + (p.route || []).map(function (r) { return '<i>→</i><span>' + esc(r) + '</span>'; }).join('') + '<i>→</i><span class="hl">' + esc(n.name) + '</span></div>' +
        kv([[t('rtt'), (p.rtt / 1000).toFixed(1) + ' s', true], [t('back2'), (+p.rssi).toFixed(0) + ' dBm · SNR ' + (+p.snr).toFixed(1)]].concat(p.upSnr != null ? [[t('there'), 'SNR ' + (+p.upSnr).toFixed(1)]] : []));
      else if (p.state === 'timeout') pingHtml = '<p class="msg">' + esc(t('noAnswer')) + '</p>';
      else if (p.state === 'notsent') pingHtml = '<p class="msg">' + esc(t('notSent')) + '</p>';
    }
    box.innerHTML = cc('sect ndetail hot', '<div class="nhead"><a href="#/nodes" class="back" aria-label="' + esc(t('back')) + '">◀</a><div><h2>' + esc(n.name) + '</h2><span class="na">' + esc(n.id) + (n.short ? ' · ' + esc(n.short) : '') + '</span></div></div>' +
      kv([[t('heardCol'), ago(n.age) + ' ' + t('agoW'), true], [t('sigCol'), n.rssi + ' dBm · SNR ' + n.snr], [t('hopsCol'), n.hops == null ? '?' : hopTxt(n.hops)], [t('battCol'), battTxt(n) + (n.mv ? ' · ' + (n.mv / 1000).toFixed(2) + ' V' : '')]]) +
      '<h3>' + esc(t('sigHist')) + '</h3>' + histSvg(d.hist) + '<h3>' + esc(t('pos')) + '</h3>' + pos +
      '<div class="nact"><a class="btn solid" href="#/chat/' + esc(n.id) + '"><span>' + esc(t('message')) + '</span></a><button class="btn" id="nping"' + (p && p.mine && p.to === n.id && (p.state === 'sending' || p.state === 'waiting') ? ' disabled' : '') + '><span>' + esc(t('ping')) + '</span></button></div>' + pingHtml);
    $('#nping').addEventListener('click', function () {
      api('/api/ping/start', { id: n.id }).then(function (r) { N.ping = r; renderNode(); pollPing(); }).catch(function (e) { toast(e.message); });
    });
  }
  function pollPing() {
    clearTimeout(N.pingT);
    N.pingT = setTimeout(function () {
      if (S.route !== 'nodes') return;
      api('/api/ping').then(function (r) { N.ping = r; renderNode(); if (r.mine && (r.state === 'sending' || r.state === 'waiting')) pollPing(); }).catch(function () { });
    }, 1000);
  }


  // ------------------------------------------------------------------ MAP (MapLibre GL: 2D, 3D relief, 3D + buildings)
  var ML = null;                         // the MapLibre module (loaded on the first visit of MAP)
  var MP = { map: null, info: null, marks: null, radio: null, tool: null, mode: 'phos', view: '2d', meas: [], prof: null, t: 0, follow: false,
             mk: [], tmk: [], feats: [] };
  try { MP.mode = localStorage.getItem('sich.maplook') || 'phos'; MP.view = localStorage.getItem('sich.mapview') || '2d'; } catch (e) { }
  var LUT = (function () {
    var S = [[0, 8, 16, 8], [0.10, 11, 24, 11], [0.30, 28, 72, 30], [0.55, 63, 146, 63], [0.78, 143, 227, 136], [1, 210, 255, 176]], o = new Uint8ClampedArray(256 * 3);
    for (var i = 0; i < 256; i++) {
      var v = i / 255, k = 0; while (k < S.length - 2 && v > S[k + 1][0]) k++;
      var tt = Math.max(0, Math.min(1, (v - S[k][0]) / (S[k + 1][0] - S[k][0])));
      for (var c = 0; c < 3; c++) o[i * 3 + c] = S[k][c + 1] + (S[k + 1][c + 1] - S[k][c + 1]) * tt;
    }
    return o;
  })();
  function tintImg(img) {           // the device's phosphor look: brightest channel -> green ramp
    var d = img.data;
    for (var i = 0; i < d.length; i += 4) { var v = Math.max(d[i], d[i + 1], d[i + 2]) * 3; d[i] = LUT[v]; d[i + 1] = LUT[v + 1]; d[i + 2] = LUT[v + 2]; }
  }
  function inflate(buf) {           // zlib (deflate with header) -> bytes
    var ds = new DecompressionStream('deflate');
    return new Response(new Blob([buf]).stream().pipeThrough(ds)).arrayBuffer();
  }
  var tileCv = null, emptyBm = null;
  function cv256() { if (!tileCv) { tileCv = document.createElement('canvas'); tileCv.width = tileCv.height = 256; } return tileCv.getContext('2d', { willReadFrequently: true }); }
  function emptyTile() { if (emptyBm) return Promise.resolve(emptyBm); return createImageBitmap(new ImageData(256, 256)).then(function (b) { emptyBm = b; return b; }); }
  function mapV() { return encodeURIComponent((MP.info && (MP.info.v || MP.info.built)) || ''); }
  // map tile (JPEG or zlib RGB565) -> ImageBitmap, tinted in the phosphor look
  function baseTile(z, x, y, mode, signal) {
    return fetch('/map/tile/' + z + '/' + x + '/' + y + '?v=' + mapV(), { credentials: 'same-origin', signal: signal }).then(function (r) {
      if (r.status === 404) return null;
      if (!r.ok) throw new Error('HTTP ' + r.status);
      if (r.headers.get('X-Kind') === '0') return r.blob().then(function (b) { return createImageBitmap(b); }).then(function (bm) {
        var ctx = cv256(); ctx.clearRect(0, 0, 256, 256); ctx.drawImage(bm, 0, 0); bm.close(); return ctx.getImageData(0, 0, 256, 256);
      });
      return r.arrayBuffer().then(inflate).then(function (ab) {
        var s = new Uint8Array(ab), img = new ImageData(256, 256), d = img.data;
        for (var i = 0, j = 0; i < 65536; i++, j += 2) {
          var v = s[j] << 8 | s[j + 1];
          d[i * 4] = (v >> 8 & 0xF8) | (v >> 13); d[i * 4 + 1] = (v >> 3 & 0xFC) | (v >> 9 & 3); d[i * 4 + 2] = (v << 3 & 0xF8) | (v >> 2 & 7); d[i * 4 + 3] = 255;
        }
        return img;
      });
    }).then(function (img) {
      if (!img) return emptyTile();
      if (mode === 'phos') tintImg(img);
      return createImageBitmap(img);
    });
  }
  // elevation tile (int16 metres, -32768 = none) -> Terrarium RGB for MapLibre's terrain
  var demCache = [];                       // the terrain and the hillshade ask for the same tiles: fetch each once (the device is slow)
  function demBytes(z, x, y) {
    var k = z + '/' + x + '/' + y + '/' + mapV();
    for (var i = 0; i < demCache.length; i++) if (demCache[i].k === k) return demCache[i].p;
    var p = fetch('/map/dem/' + z + '/' + x + '/' + y + '?v=' + mapV(), { credentials: 'same-origin' }).then(function (r) {
      if (!r.ok) throw new Error('HTTP ' + r.status);
      return r.arrayBuffer();
    });
    p.catch(function () { demCache = demCache.filter(function (c) { return c.k !== k; }); });
    demCache.push({ k: k, p: p }); if (demCache.length > 48) demCache.shift();
    return p;
  }
  function demTile(z, x, y) {
    return demBytes(z, x, y).then(function (ab) {
      if (ab.byteLength < 131072) throw new Error('bad DEM tile');
      var h = new Int16Array(ab, 0, 65536), img = new ImageData(256, 256), d = img.data, sum = 0, n = 0, i;
      for (i = 0; i < 65536; i++) if (h[i] !== -32768) { sum += h[i]; n++; }
      var fill = n ? sum / n : 0, last = fill;
      for (i = 0; i < 65536; i++) {
        var e = h[i]; if (e === -32768) e = (i % 256) ? last : fill; last = e;        // holes: the neighbour on the left, else the mean
        var v = e + 32768;
        d[i * 4] = v >> 8; d[i * 4 + 1] = v & 255; d[i * 4 + 2] = 0; d[i * 4 + 3] = 255;
      }
      return createImageBitmap(img);
    });
  }
  function loadML() {
    if (ML) return Promise.resolve(ML);
    return import('./vendor/maplibre-gl.mjs').then(function (m) {
      ML = m;
      ML.setWorkerUrl(new URL('vendor/maplibre-gl-worker.mjs', location.href).href);
      ML.addProtocol('sich', function (p, ac) {                       // sich://base/<look>/z/x/y , sich://dem/z/x/y
        var q = /^sich:\/\/(base|dem)\/(?:(phos|orig)\/)?(\d+)\/(\d+)\/(\d+)/.exec(p.url);
        if (!q) return Promise.reject(new Error('bad tile url'));
        var pr = q[1] === 'dem' ? demTile(q[3], q[4], q[5]) : baseTile(q[3], q[4], q[5], q[2], ac.signal);
        return pr.then(function (bm) { return { data: bm }; });
      });
      return ML;
    });
  }
  function hasWebGL() {                      // MapLibre 6 needs WebGL 2
    try { var c = document.createElement('canvas'), g = c.getContext('webgl2'); if (!g) return false; var lc = g.getExtension('WEBGL_lose_context'); if (lc) lc.loseContext(); return true; } catch (e) { return false; }
  }
  function ptText(la, lo) { return '◎ POINT ' + Math.abs(la).toFixed(5) + (la < 0 ? 'S' : 'N') + ' ' + Math.abs(lo).toFixed(5) + (lo < 0 ? 'W' : 'E'); }
  function openMap() {
    var m = $('#main'), gen = MP.gen = (MP.gen || 0) + 1;
    m.innerHTML = '<div class="mapwrap"><div id="map" role="application" aria-label="' + esc(t('map')) + '"></div>' +
      '<div class="mtools" role="toolbar">' + [['point', '◎ ' + t('tPoint')], ['measure', '⟷ ' + t('tMeasure')], ['profile', '◢ ' + t('tProfile')]].map(function (b) {
        return '<button class="mbtn" data-tool="' + b[0] + '" aria-pressed="false">' + esc(b[1]) + '</button>'; }).join('') + '</div>' +
      '<div class="mtools right"><button class="mbtn" id="mme">⌖ ' + esc(t('me')) + '</button><button class="mbtn" id="mlook" aria-pressed="' + (MP.mode === 'phos') + '">' + esc(MP.mode === 'phos' ? t('phosphor') : t('original')) + '</button></div>' +
      '<div class="mtools views" role="group" aria-label="' + esc(t('mapView')) + '">' + [['2d', '2D'], ['3d', '3D'], ['3db', t('v3db')]].map(function (v) {
        return '<button class="mbtn" data-view="' + v[0] + '" aria-pressed="false">' + esc(v[1]) + '</button>'; }).join('') + '</div>' +
      '<div class="mhint" id="mhint"></div><div class="mcoord" id="mcoord"></div><aside class="mpanel" id="mpanel" hidden></aside><div class="mbanner" id="mbanner" hidden></div></div>';
    if (!hasWebGL()) { var bn = $('#mbanner'); bn.hidden = false; bn.innerHTML = '<b>' + esc(t('noWebGL')) + '</b>'; return; }
    Promise.all([api('/api/map'), api('/api/map/marks'), api('/api/radio').catch(function () { return null; }), loadML()]).then(function (r) {
      if (gen !== MP.gen || S.route !== 'map' || !$('#map')) return;          // the user went elsewhere meanwhile
      MP.info = r[0]; MP.marks = r[1]; MP.radio = r[2]; buildMap();
    }).catch(function (e) { if (gen === MP.gen && S.route === 'map' && e.message !== 'login') m.innerHTML = '<p class="msg">' + esc(t('fail2') + e.message) + '</p>'; });
  }
  function bldPaint(mode) {
    var h = ['coalesce', ['get', 'height'], 8];
    return mode === 'phos'
      ? { 'fill-extrusion-color': ['interpolate', ['linear'], h, 0, '#1d3a1b', 40, '#4f9a49', 120, '#b8f0a8'], 'fill-extrusion-height': h,
          'fill-extrusion-base': ['coalesce', ['get', 'min_height'], 0], 'fill-extrusion-opacity': 0.88, 'fill-extrusion-vertical-gradient': true }
      : { 'fill-extrusion-color': ['interpolate', ['linear'], h, 0, '#4d3615', 60, '#c58a2c'], 'fill-extrusion-height': h,
          'fill-extrusion-base': ['coalesce', ['get', 'min_height'], 0], 'fill-extrusion-opacity': 0.9, 'fill-extrusion-vertical-gradient': true };
  }
  function buildMap() {
    if (MP.map) { MP.map.remove(); MP.map = null; }
    MP.mk = []; MP.tmk = []; MP.feats = []; MP.ready = false;
    var info = MP.info, mk = MP.marks, bb = info.open ? info.bbox : null;
    var style = { version: 8, sources: {}, layers: [{ id: 'bg', type: 'background', paint: { 'background-color': info.open ? (MP.mode === 'phos' ? '#060c06' : '#111111') : 'rgba(0,0,0,0)' } }] };
    if (info.open) {
      style.sources.base = { type: 'raster', tiles: ['sich://base/' + MP.mode + '/{z}/{x}/{y}'], tileSize: 256, minzoom: info.minZoom, maxzoom: info.maxZoom, bounds: bb,
        attribution: '© OpenStreetMap contributors · Copernicus DEM · ' + esc(info.name) };
      style.layers.push({ id: 'base', type: 'raster', source: 'base', paint: { 'raster-fade-duration': 0 } });
      if (info.dem) {
        var dem = { type: 'raster-dem', tiles: ['sich://dem/{z}/{x}/{y}'], tileSize: 256, minzoom: info.dem.zmin, maxzoom: info.dem.zmax, encoding: 'terrarium', bounds: bb };
        style.sources.dem = dem; style.sources.hs = JSON.parse(JSON.stringify(dem));
        style.layers.push({ id: 'hs', type: 'hillshade', source: 'hs', layout: { visibility: 'none' },
          paint: { 'hillshade-exaggeration': 0.35, 'hillshade-shadow-color': '#000000', 'hillshade-highlight-color': MP.mode === 'phos' ? '#2c5a28' : '#5a4520', 'hillshade-accent-color': '#000000' } });
      }
      if (info.bld) {
        style.sources.bld = { type: 'vector', tiles: [location.origin + '/map/bld/{z}/{x}/{y}?v=' + mapV()], minzoom: info.bld.zmin, maxzoom: info.bld.zmax, bounds: bb };
        style.layers.push({ id: 'bld', type: 'fill-extrusion', source: 'bld', 'source-layer': 'buildings', minzoom: info.bld.zmin - 0.5, layout: { visibility: 'none' },
          filter: ['in', ['get', 'kind'], ['literal', ['building', 'building_part']]], paint: bldPaint(MP.mode) });
      }
    }
    style.sources.tool = { type: 'geojson', data: { type: 'FeatureCollection', features: [] } };
    style.layers.push(
      { id: 'tool-dash', type: 'line', source: 'tool', filter: ['==', ['get', 'k'], 'dash'], paint: { 'line-color': '#d2ffb0', 'line-width': 2, 'line-dasharray': [3, 3] } },
      { id: 'tool-line', type: 'line', source: 'tool', filter: ['==', ['get', 'k'], 'line'], paint: { 'line-color': '#d2ffb0', 'line-width': 2.5 } },
      { id: 'tool-vtx', type: 'circle', source: 'tool', filter: ['==', ['get', 'k'], 'vtx'], paint: { 'circle-radius': 4, 'circle-color': '#081008', 'circle-stroke-color': '#d2ffb0', 'circle-stroke-width': 2 } },
      { id: 'tool-ring', type: 'circle', source: 'tool', filter: ['==', ['get', 'k'], 'ring'], paint: { 'circle-radius': 8, 'circle-opacity': 0, 'circle-stroke-color': '#d2ffb0', 'circle-stroke-width': 2 } });
    // map zoom = tile zoom - 1 (MapLibre's world is 512 px, our tiles are 256 px); up to 2x overzoom
    var opts = { container: 'map', style: style, attributionControl: { compact: true }, maxZoom: info.open ? info.maxZoom + 1 : 18, minZoom: info.open ? Math.max(0, info.minZoom - 2) : 2,
                 maxPitch: 0, dragRotate: false, pitchWithRotate: true, fadeDuration: 0, center: [30.52, 50.45], zoom: 6 };
    if (info.open) {
      var pw = (bb[2] - bb[0]) * 0.5, ph = (bb[3] - bb[1]) * 0.5;
      opts.maxBounds = [[bb[0] - pw, bb[1] - ph], [bb[2] + pw, bb[3] + ph]];
      if (mk.me && mk.me.lon > bb[0] - pw * 0.4 && mk.me.lon < bb[2] + pw * 0.4 && mk.me.lat > bb[1] - ph * 0.4 && mk.me.lat < bb[3] + ph * 0.4) { opts.center = [mk.me.lon, mk.me.lat]; opts.zoom = Math.min(info.maxZoom - 1, 14); }
      else opts.bounds = [[bb[0], bb[1]], [bb[2], bb[3]]];
    }
    var map;
    try { map = new ML.Map(opts); } catch (e) { var bw0 = $('#mbanner'); bw0.hidden = false; bw0.innerHTML = '<b>' + esc(t('noWebGL')) + '</b>'; return; }
    MP.map = map;
    map.touchZoomRotate.disableRotation(); map.touchPitch.disable(); map.keyboard.disableRotation();
    MP.nav = null;
    map.addControl(new ML.ScaleControl({ unit: 'metric' }), 'bottom-left');
    map.on('error', function (e) { if (!(e && (e.tile || e.sourceId))) console.warn('map:', e && e.error ? e.error.message : e); });   // a missing tile is not news
    var banner = $('#mbanner');
    if (info.open) {
      if (!('DecompressionStream' in window)) { banner.hidden = false; banner.innerHTML = '<b>' + esc(t('oldBrowser')) + '</b>'; }
    } else {
      banner.hidden = false; banner.innerHTML = '<b>' + esc(t('noMapT')) + '</b> ' + esc(t('noMapH'));
      $('#map').classList.add('grid');
      var pts = [];
      if (mk.me) pts.push([mk.me.lon, mk.me.lat]);
      mk.nodes.forEach(function (n) { pts.push([n.lon, n.lat]); });
      if (pts.length > 1) { var w = 180, s2 = 90, e2 = -180, n2 = -90; pts.forEach(function (p) { w = Math.min(w, p[0]); e2 = Math.max(e2, p[0]); s2 = Math.min(s2, p[1]); n2 = Math.max(n2, p[1]); });
        map.fitBounds([[w, s2], [e2, n2]], { padding: 60, animate: false, maxZoom: 15 }); }
      else if (pts.length) map.jumpTo({ center: pts[0], zoom: 13 });
    }
    map.on('click', onMapClick);
    map.on('mousemove', function (e) { var c = $('#mcoord'); if (c) c.textContent = fmtLL(e.lngLat.lat, e.lngLat.lng); });
    map.on('dragstart', function () { MP.follow = false; });
    map.on('load', function () { MP.ready = true; drawMarks(); applyView(false); refreshTool(); });
    document.querySelectorAll('[data-tool]').forEach(function (b) { b.addEventListener('click', function () { setTool(MP.tool === b.getAttribute('data-tool') ? null : b.getAttribute('data-tool')); }); });
    document.querySelectorAll('[data-view]').forEach(function (b) {
      b.addEventListener('click', function () {
        var v = b.getAttribute('data-view');
        if (v !== '2d' && !(info.open && info.dem)) { toast(t('noDem')); return; }
        if (v === '3db' && !info.bld) { toast(t('noBld')); }
        MP.view = v; try { localStorage.setItem('sich.mapview', v); } catch (x) { }
        applyView(true);
      });
    });
    $('#mme').addEventListener('click', function () {
      if (!MP.marks.me) { toast(t('noFix')); return; }
      MP.follow = true; map.easeTo({ center: [MP.marks.me.lon, MP.marks.me.lat], zoom: Math.max(map.getZoom(), 14) });
    });
    $('#mlook').addEventListener('click', function () {
      MP.mode = MP.mode === 'phos' ? 'orig' : 'phos';
      try { localStorage.setItem('sich.maplook', MP.mode); } catch (x) { }
      this.textContent = MP.mode === 'phos' ? t('phosphor') : t('original'); this.setAttribute('aria-pressed', String(MP.mode === 'phos'));
      if (map.getSource('base')) map.getSource('base').setTiles(['sich://base/' + MP.mode + '/{z}/{x}/{y}']);
      if (map.getLayer('bg') && info.open) map.setPaintProperty('bg', 'background-color', MP.mode === 'phos' ? '#060c06' : '#111111');
      if (map.getLayer('bld')) { var bp = bldPaint(MP.mode); Object.keys(bp).forEach(function (k) { map.setPaintProperty('bld', k, bp[k]); }); }
      if (map.getLayer('hs')) map.setPaintProperty('hs', 'hillshade-highlight-color', MP.mode === 'phos' ? '#2c5a28' : '#5a4520');
      if (MP.view !== '2d' && MP.ready) setSky(map);
      $('#map').classList.toggle('orig', MP.mode !== 'phos');
    });
    $('#map').classList.toggle('orig', MP.mode !== 'phos');
    setTool(null);
    clearInterval(MP.t);
    MP.t = setInterval(function () {
      if (S.route !== 'map' || !S.inApp || !MP.map) { clearInterval(MP.t); return; }
      api('/api/map/marks').then(function (d) { if (!MP.map) return; MP.marks = d; drawMarks(); if (MP.follow && d.me) MP.map.panTo([d.me.lon, d.me.lat]); }).catch(function () { });
    }, 8000);
  }
  // 2D: flat, north up. 3D: relief (terrain + hillshade), tilt and turn. 3D + buildings: the same with the houses
  function setSky(map) {
    try { map.setSky({ 'sky-color': MP.mode === 'phos' ? '#0c1a0c' : '#1a1a1a', 'horizon-color': MP.mode === 'phos' ? '#1d3a1b' : '#333333', 'fog-color': MP.mode === 'phos' ? '#060c06' : '#111111',
      'sky-horizon-blend': 0.6, 'horizon-fog-blend': 0.7, 'fog-ground-blend': 0.5 }); } catch (e) { }
  }
  function applyView(animate) {
    var map = MP.map, info = MP.info; if (!map || !MP.ready) return;
    var v = info.open && info.dem ? MP.view : '2d';
    document.querySelectorAll('[data-view]').forEach(function (b) {
      var bv = b.getAttribute('data-view');
      b.setAttribute('aria-pressed', String(bv === v));
      b.classList.toggle('off', bv !== '2d' && !(info.open && info.dem) || (bv === '3db' && !info.bld));
    });
    var three = v !== '2d';
    if (MP.nav) map.removeControl(MP.nav);                          // 2D: no compass (north stays up)
    MP.nav = new ML.NavigationControl({ visualizePitch: three, showCompass: three });
    map.addControl(MP.nav, 'top-left');
    var cam = { duration: animate ? 700 : 0 };
    if (three) {
      map.setTerrain({ source: 'dem', exaggeration: 1.5 });
      setSky(map);
      map.setMaxPitch(80);
      map.dragRotate.enable(); map.touchZoomRotate.enableRotation(); map.touchPitch.enable(); map.keyboard.enableRotation();
      cam.pitch = Math.max(map.getPitch(), 60);
      var zNeed = v === '3db' && info.bld ? info.bld.zmin + 0.5 : info.dem.zmin;       // terrain below its lowest tiles would be flat
      if (map.getZoom() < zNeed) cam.zoom = zNeed;
    } else {
      map.setTerrain(null);
      map.dragRotate.disable(); map.touchZoomRotate.disableRotation(); map.touchPitch.disable(); map.keyboard.disableRotation();
      cam.pitch = 0; cam.bearing = 0;
      setTimeout(function () { if (MP.map === map && MP.view === '2d') map.setMaxPitch(0); }, animate ? 750 : 0);
    }
    map.easeTo(cam);                                                 // one move: a second easeTo would cancel the tilt
    if (map.getLayer('hs')) map.setLayoutProperty('hs', 'visibility', three ? 'visible' : 'none');
    if (map.getLayer('bld')) map.setLayoutProperty('bld', 'visibility', v === '3db' ? 'visible' : 'none');
  }
  // markers: HTML elements (they follow the terrain in 3D)
  function mkEl(cls, html, w, h) { var d = document.createElement('div'); d.className = 'mk ' + cls; d.innerHTML = html; d.style.width = w + 'px'; d.style.height = h + 'px'; return d; }
  function addMk(list, el, ll, opts) { var m = new ML.Marker(Object.assign({ element: el }, opts || {})).setLngLat([ll[1], ll[0]]).addTo(MP.map); list.push(m); return m; }
  function onMk(el, ll, fn) {                // a marker under a measure / path click counts as that spot
    el.addEventListener('click', function (e) {
      e.stopPropagation(); MP.mkClick = Date.now();
      if (MP.tool === 'measure' || MP.tool === 'profile') onMapClick({ lngLat: { lat: ll[0], lng: ll[1] } }); else fn();
    });
  }
  function drawMarks() {
    if (!MP.map) return;
    MP.mk.forEach(function (m) { m.remove(); }); MP.mk = [];
    var mk = MP.marks;
    mk.points.forEach(function (p) {
      var el = mkEl('pt', '<i>◎</i><span>' + esc(p.from) + '</span>', 14, 14);
      onMk(el, [p.lat, p.lon], function () { showPoint(p.lat, p.lon, p.from + (p.ts ? ' · ' + clock(p.ts) : '')); });
      addMk(MP.mk, el, [p.lat, p.lon]);
    });
    mk.nodes.forEach(function (n) {
      var el = mkEl('nd' + (n.age > 900 ? ' stale' : ''), '<i></i><span>' + esc(n.name) + '</span>', 12, 12);
      el.addEventListener('click', function (e) { e.stopPropagation(); MP.mkClick = Date.now(); showNode(n); });
      addMk(MP.mk, el, [n.lat, n.lon]);
    });
    mk.sos.forEach(function (s) {
      var el = mkEl('sos' + (s.cancelled ? ' off' : ''), '<span>SOS ' + esc(s.name) + '</span>', 16, 16);
      onMk(el, [s.lat, s.lon], function () { showPoint(s.lat, s.lon, 'SOS ' + s.type + ' · ' + s.name + (s.cancelled ? ' · ' + t('cancelled') : '') + ' · ' + ago(s.ago) + ' ' + t('agoW')); });
      addMk(MP.mk, el, [s.lat, s.lon]);
    });
    if (mk.me) {
      var el = mkEl('me' + (mk.me.live ? '' : ' last') + (mk.mySos ? ' sos' : ''), '<i></i><span>' + esc(mk.name) + '</span>', 18, 18);
      onMk(el, [mk.me.lat, mk.me.lon], function () { showPoint(mk.me.lat, mk.me.lon, t('you') + (mk.me.live ? '' : ' · ' + t('lastFix'))); });
      addMk(MP.mk, el, [mk.me.lat, mk.me.lon]);
    }
  }
  // the tool overlay: lines / points in a GeoJSON layer, labels as markers
  function clearTool() { MP.feats = []; MP.tmk.forEach(function (m) { m.remove(); }); MP.tmk = []; refreshTool(); }
  function feat(k, coords) { MP.feats.push({ type: 'Feature', properties: { k: k }, geometry: k === 'vtx' || k === 'ring' ? { type: 'Point', coordinates: [coords[1], coords[0]] } : { type: 'LineString', coordinates: coords.map(function (c) { return [c[1], c[0]]; }) } }); }
  function refreshTool() { var s = MP.map && MP.map.getSource('tool'); if (s) s.setData({ type: 'FeatureCollection', features: MP.feats }); }
  function label(ll, cls, html, opts, sz) { addMk(MP.tmk, mkEl(cls, html, sz || 0, sz || 0), ll, opts); }
  function setTool(tl) {
    MP.tool = tl;
    document.querySelectorAll('[data-tool]').forEach(function (b) { b.setAttribute('aria-pressed', String(b.getAttribute('data-tool') === tl)); });
    $('#mhint').textContent = tl ? t('h_' + tl) : '';
    $('#mhint').style.display = tl ? '' : 'none';
    if (MP.map) MP.map.getCanvas().style.cursor = tl ? 'crosshair' : '';
    if (tl !== 'measure') { MP.meas = []; }
    if (tl !== 'profile') MP.prof = null;
    clearTool();
    closePanel();
    if (tl === 'profile' && MP.marks.me) { MP.prof = { a: [MP.marks.me.lat, MP.marks.me.lon], aName: t('you') }; drawProfileLine(); }
  }
  function onMapClick(e) {
    if (e.originalEvent && (Date.now() - (MP.mkClick || 0) < 300 || (e.originalEvent.target && e.originalEvent.target.closest && e.originalEvent.target.closest('.maplibregl-marker')))) return;
    var la = e.lngLat.lat, lo = e.lngLat.lng;
    MP.follow = false;
    if (MP.tool === 'measure') { MP.meas.push([la, lo]); drawMeasure(); return; }
    if (MP.tool === 'profile') {
      if (!MP.prof || !MP.prof.a) { MP.prof = { a: [la, lo], aName: '' }; drawProfileLine(); return; }
      MP.prof.b = [la, lo]; MP.prof.bName = ''; runProfile(); return;
    }
    if (MP.tool === 'point' || !MP.tool) showPoint(la, lo, t('picked'));
  }
  function geoDist(a, b) {
    var k = Math.PI / 180, p1 = a[0] * k, p2 = b[0] * k, dp = (b[0] - a[0]) * k, dl = (b[1] - a[1]) * k;
    var h = Math.sin(dp / 2) * Math.sin(dp / 2) + Math.cos(p1) * Math.cos(p2) * Math.sin(dl / 2) * Math.sin(dl / 2);
    var brg = (Math.atan2(Math.sin(dl) * Math.cos(p2), Math.cos(p1) * Math.sin(p2) - Math.sin(p1) * Math.cos(p2) * Math.cos(dl)) / k + 360) % 360;
    return { m: 2 * 6371000 * Math.atan2(Math.sqrt(h), Math.sqrt(1 - h)), b: brg };
  }
  function drawMeasure() {
    clearTool();
    var pts = MP.meas, tot = 0, rows = [];
    if (pts.length > 1) feat('dash', pts);
    pts.forEach(function (p, i) {
      feat('vtx', p);
      if (i) { var d = geoDist(pts[i - 1], p); tot += d.m; rows.push([String(i), fmtDist(d.m) + ' · ' + Math.round(d.b) + '° ' + compass(d.b)]);
        label(p, 'mlab', '<span>' + fmtDist(tot) + '</span>', { anchor: 'bottom-left', offset: [8, -6] }); }
    });
    refreshTool();
    openPanel('<h3>' + esc(t('tMeasure')) + '</h3>' + (pts.length < 2 ? '<p class="na">' + esc(t('h_measure')) + '</p>' :
      kv([[t('total'), fmtDist(tot), true]].concat(rows)) ) +
      '<div class="pact"><button class="btn quiet" id="mundo"' + (pts.length ? '' : ' disabled') + '><span>' + esc(t('undo')) + '</span></button><button class="btn quiet" id="mclr"><span>' + esc(t('clear')) + '</span></button></div>');
    $('#mundo').addEventListener('click', function () { MP.meas.pop(); drawMeasure(); });
    $('#mclr').addEventListener('click', function () { MP.meas = []; drawMeasure(); });
  }
  function openPanel(html) { var p = $('#mpanel'); p.hidden = false; p.innerHTML = '<button class="pclose" id="pclose" aria-label="' + esc(t('close')) + '">✕</button>' + html; $('#pclose').addEventListener('click', function () { closePanel(); if (MP.tool) setTool(null); }); }
  function closePanel() { var p = $('#mpanel'); if (p) { p.hidden = true; p.innerHTML = ''; } }
  function showPoint(la, lo, title) {
    if (MP.tool !== 'measure' && MP.tool !== 'profile') { clearTool(); feat('ring', [la, lo]); refreshTool(); }
    var me = MP.marks.me, d = me ? geoDist([me.lat, me.lon], [la, lo]) : null;
    var net = C.list && C.list.chats.filter(function (c) { return c.peer === 'all'; })[0];
    var peers = '<option value="all">' + esc(net ? net.name : 'SICH') + '</option>' + (C.nodes || MP.marks.nodes).map(function (n) { return '<option value="' + esc(n.id) + '">' + esc(n.name) + '</option>'; }).join('');
    openPanel('<h3>◎ ' + esc(title) + '</h3><div class="coords big">' + fmtLL(la, lo) + '</div>' +
      (d ? '<p class="na">' + esc(t('fromYou')) + ' ' + fmtDist(d.m) + ' · ' + Math.round(d.b) + '° ' + compass(d.b) + '</p>' : '') +
      '<div class="pact"><select class="field" id="ptto" aria-label="' + esc(t('sendTo')) + '">' + peers + '</select><button class="btn solid" id="ptsend"><span>' + esc(t('sendPt')) + '</span></button></div>' +
      '<div class="pact"><button class="btn quiet" id="ptcopy"><span>' + esc(t('copy')) + '</span></button><button class="btn quiet" id="ptprof"' + (me ? '' : ' disabled') + '><span>' + esc(t('profTo')) + '</span></button></div>');
    if (!net) loadChats().then(function () {             // our network's name (the select is built before the list came)
      var n2 = C.list && C.list.chats.filter(function (c) { return c.peer === 'all'; })[0], o = $('#ptto');
      if (n2 && o && o.options[0]) o.options[0].textContent = n2.name;
    });
    $('#ptsend').addEventListener('click', function () {
      var to = $('#ptto').value;
      api('/api/chat/send', { peer: to, text: ptText(la, lo) }).then(function () { toast(t('ptSent')); }).catch(function (e) { toast(t('fail2') + e.message); });
    });
    $('#ptcopy').addEventListener('click', function () { var v = la.toFixed(5) + ', ' + lo.toFixed(5); try { navigator.clipboard.writeText(v).then(function () { toast(t('copied') + ' ' + v); }, function () { toast(v); }); } catch (x) { toast(v); } });
    var pp = $('#ptprof'); if (pp && me) pp.addEventListener('click', function () { setTool('profile'); MP.prof = { a: [me.lat, me.lon], aName: t('you'), b: [la, lo], bName: title }; runProfile(); });
  }
  function showNode(n) {
    var me = MP.marks.me, d = me ? geoDist([me.lat, me.lon], [n.lat, n.lon]) : null;
    if (MP.tool === 'profile') { if (!MP.prof || !MP.prof.a) { MP.prof = { a: [n.lat, n.lon], aName: n.name }; drawProfileLine(); } else { MP.prof.b = [n.lat, n.lon]; MP.prof.bName = n.name; MP.prof.bAlt = n.alt; runProfile(); } return; }
    if (MP.tool === 'measure') { MP.meas.push([n.lat, n.lon]); drawMeasure(); return; }
    openPanel('<h3>' + esc(n.name) + '</h3><p class="na">' + esc(n.id) + '</p>' + kv([[t('heardCol'), ago(n.age) + ' ' + t('agoW'), true], [t('sigCol'), n.rssi + ' dBm · SNR ' + n.snr], [t('hopsCol'), n.hops == null ? '?' : hopTxt(n.hops)]]
      .concat(d ? [[t('distCol'), fmtDist(d.m) + ' · ' + Math.round(d.b) + '° ' + compass(d.b)]] : []).concat([[t('posAge'), ago(n.posAge) + ' ' + t('agoW')]])) +
      '<div class="pact"><a class="btn solid" href="#/chat/' + esc(n.id) + '"><span>' + esc(t('message')) + '</span></a><a class="btn quiet" href="#/nodes/' + esc(n.id) + '"><span>' + esc(t('nodeCard')) + '</span></a>' +
      (me ? '<button class="btn quiet" id="nprof"><span>' + esc(t('profTo')) + '</span></button>' : '') + '</div>');
    var np = $('#nprof'); if (np) np.addEventListener('click', function () { setTool('profile'); MP.prof = { a: [me.lat, me.lon], aName: t('you'), b: [n.lat, n.lon], bName: n.name }; runProfile(); });
  }
  function drawProfileLine() {
    clearTool(); var p = MP.prof; if (!p) return;
    if (p.a) label(p.a, 'ab', '<span>A</span>', { anchor: 'center' }, 18);
    if (p.b) { label(p.b, 'ab', '<span>B</span>', { anchor: 'center' }, 18); feat('line', [p.a, p.b]); }
    refreshTool();
    if (!p.b) openPanel('<h3>' + esc(t('tProfile')) + '</h3><p class="na">' + esc(p.a ? t('h_profileB') : t('h_profile')) + '</p>');
  }
  // ---- radio path: terrain (4/3 earth), line of sight, 1st Fresnel zone, knife-edge loss, link margin
  function runProfile() {
    var p = MP.prof; drawProfileLine();
    openPanel('<h3>' + esc(t('tProfile')) + '</h3><p class="na">…</p>');
    api('/api/map/profile', { a: p.a, b: p.b, n: 240 }).then(function (d) { p.d = d; if (p.ha == null) { p.ha = 2; p.hb = 2; } renderProfile(); })
      .catch(function (e) { openPanel('<h3>' + esc(t('tProfile')) + '</h3><p class="msg">' + esc(e.message) + '</p>'); });
  }
  function pathCalc(p) {
    var d = p.d, n = d.elev.length, D = d.dist, lam = 299.792458 / d.freq, kR = 6371000 * 4 / 3;
    var e = d.elev.slice(), last = null;
    for (var i = 0; i < n; i++) { if (e[i] == null) e[i] = last; else last = e[i]; }       // holes: carry the last known
    for (i = n - 1, last = null; i >= 0; i--) { if (e[i] == null) e[i] = last; else last = e[i]; }
    if (e[0] == null) return null;
    var ya = e[0] + p.ha, yb = e[n - 1] + p.hb, worst = { v: -1e9 }, minClr = 1e9, pts = [];
    for (i = 0; i < n; i++) {
      var x = D * i / (n - 1), d1 = x, d2 = D - x;
      var bulge = d1 * d2 / (2 * kR), ground = e[i] + bulge, los = ya + (yb - ya) * x / D;
      var f1 = (d1 > 0 && d2 > 0) ? Math.sqrt(lam * d1 * d2 / D) : 0;
      var h = ground - los;                                              // > 0 = above the line of sight
      var v = f1 > 0 ? h * Math.sqrt(2 / lam * (1 / d1 + 1 / d2)) : -9;
      pts.push({ x: x, g: ground, los: los, f1: f1 });
      if (i > 0 && i < n - 1) { if (v > worst.v) worst = { v: v, x: x, h: h, f1: f1 }; var c = f1 ? -h / f1 : 1e9; if (c < minClr) minClr = c; }
    }
    var J = worst.v > -0.78 ? 6.9 + 20 * Math.log10(Math.sqrt((worst.v - 0.1) * (worst.v - 0.1) + 1) + worst.v - 0.1) : 0;
    var fspl = 20 * Math.log10(D / 1000) + 20 * Math.log10(d.freq) + 32.44;
    var r = MP.radio, budget = r ? r.cur.txOut - sensOf(r.cur.sf, r.cur.bw) : null;
    return { pts: pts, worst: worst, minClr: minClr, J: J, fspl: fspl, budget: budget, margin: budget != null ? budget - fspl - J : null, ya: ya, yb: yb };
  }
  function renderProfile() {
    var p = MP.prof, d = p.d, c = pathCalc(p);
    if (!c) { openPanel('<h3>' + esc(t('tProfile')) + '</h3><p class="msg">' + esc(t('noElev')) + '</p>'); return; }
    var W = 560, H = 210, pad = 6, lo = 1e9, hi = -1e9;
    c.pts.forEach(function (q) { lo = Math.min(lo, q.g, q.los - q.f1); hi = Math.max(hi, q.g, q.los + q.f1); });
    var rng = Math.max(20, hi - lo); lo -= rng * 0.08; hi += rng * 0.12;
    var X = function (x) { return (x / d.dist * W).toFixed(1); }, Y = function (y) { return (H - pad - (y - lo) / (hi - lo) * (H - 2 * pad)).toFixed(1); };
    var ground = 'M0,' + H + ' ' + c.pts.map(function (q) { return 'L' + X(q.x) + ',' + Y(q.g); }).join(' ') + ' L' + W + ',' + H + ' Z';
    var fu = c.pts.map(function (q, i) { return (i ? 'L' : 'M') + X(q.x) + ',' + Y(q.los + q.f1); }).join(' ');
    var fl = c.pts.map(function (q, i) { return (i ? 'L' : 'M') + X(q.x) + ',' + Y(q.los - q.f1); }).join(' ');
    var f6 = c.pts.map(function (q, i) { return (i ? 'L' : 'M') + X(q.x) + ',' + Y(q.los - 0.6 * q.f1); }).join(' ');
    var verdict = c.minClr >= 0.6 ? ['clear', t('vClear')] : c.minClr >= 0 ? ['part', t('vPart')] : ['block', t('vBlock')];
    var mg = c.margin, odds = mg == null ? '' : mg >= 10 ? t('oGood') : mg >= 0 ? t('oMarg') : t('oBad');
    var svg = '<svg class="psvg" viewBox="0 0 ' + W + ' ' + H + '" preserveAspectRatio="none" aria-label="' + esc(t('tProfile')) + '">' +
      '<path d="' + ground + '" fill="rgba(143,227,136,.16)" stroke="#8fe388" stroke-width="1.5" vector-effect="non-scaling-stroke"/>' +
      '<path d="' + fu + '" fill="none" stroke="#3f6e3b" stroke-dasharray="3 4" vector-effect="non-scaling-stroke"/>' +
      '<path d="' + fl + '" fill="none" stroke="#3f6e3b" stroke-dasharray="3 4" vector-effect="non-scaling-stroke"/>' +
      '<path d="' + f6 + '" fill="none" stroke="#d2ffb0" stroke-opacity=".45" stroke-dasharray="1 4" vector-effect="non-scaling-stroke"/>' +
      '<line x1="0" y1="' + Y(c.ya) + '" x2="' + W + '" y2="' + Y(c.yb) + '" stroke="#d2ffb0" stroke-width="2" vector-effect="non-scaling-stroke"/>' +
      (c.worst.x != null ? '<circle cx="' + X(c.worst.x) + '" cy="' + Y(c.pts[0].los + (c.yb - c.ya) * c.worst.x / d.dist + c.worst.h) + '" r="4" fill="' + (verdict[0] === 'clear' ? '#8fe388' : '#d2ffb0') + '"/>' : '') +
      '<text x="4" y="14" class="pl">A ' + esc(p.aName || '') + '</text><text x="' + (W - 4) + '" y="14" class="pl" text-anchor="end">B ' + esc(p.bName || '') + '</text></svg>';
    openPanel('<h3>' + esc(t('tProfile')) + '</h3><div class="verdict ' + verdict[0] + '">' + esc(verdict[1]) + '</div>' + svg +
      '<div class="pl2"><span>0</span><span>' + fmtDist(d.dist) + '</span></div>' +
      '<div class="pact hts"><label>' + esc(t('antA')) + ' <input class="field num" type="number" id="ha" min="0" max="200" step="0.5" value="' + p.ha + '"> m</label><label>' + esc(t('antB')) + ' <input class="field num" type="number" id="hb" min="0" max="200" step="0.5" value="' + p.hb + '"> m</label></div>' +
      kv([[t('distCol'), fmtDist(d.dist) + ' · ' + Math.round(d.brg) + '° ' + compass(d.brg), true],
          [t('clearance'), c.minClr >= 9e8 ? '\u2013' : c.minClr >= 0 ? Math.round(c.minClr * 100) + '% F1 ' + t('free') : '<b class="warn">' + Math.round(c.worst.h) + ' m ' + t('aboveLos') + '</b>'],
          [t('fspl'), c.fspl.toFixed(1) + ' dB'], [t('diffr'), c.J.toFixed(1) + ' dB']].concat(c.budget != null ? [[t('budget'), c.budget.toFixed(1) + ' dB'], [t('margin'), '<b class="' + (mg >= 10 ? '' : 'warn') + '">' + mg.toFixed(1) + ' dB · ' + esc(odds) + '</b>']] : [])) +
      '<p class="na small">' + esc(t('profNote')) + (d.have < d.elev.length ? ' ' + esc(t('profHoles')) : '') + '</p>');
    ['ha', 'hb'].forEach(function (k) { $('#' + k).addEventListener('change', function (e) { var v = parseFloat(e.target.value); if (v >= 0 && v <= 200) { p[k] = v; renderProfile(); } }); });
  }

  // ------------------------------------------------------------------ RADIO
  var R = { d: null, form: null, busy: false };
  try { if (localStorage.getItem('sich.maplook') === 'orig') MP.mode = 'orig'; } catch (x) { }
  var SNR = { 7: -7.5, 8: -10, 9: -12.5, 10: -15, 11: -17.5, 12: -20 };
  function airMs(len, sf, bw, cr, pre) {
    var ts = Math.pow(2, sf) / bw, de = ts > 16 ? 1 : 0;
    var n = 8 + Math.max(Math.ceil((8 * len - 4 * sf + 28 + 16) / (4 * (sf - 2 * de))) * cr, 0);
    return (pre + 4.25) * ts + n * ts;
  }
  function sensOf(sf, bw) { return -174 + 10 * Math.log10(bw * 1000) + 6 + SNR[sf]; }
  // ERC 70-03 annex 1 h1.3-h1.8 / UK IR2030: the whole channel (f +- bw/2) must sit in one sub-band
  var SUB = [[863, 865, 14, 0.001], [865, 868.6, 14, 0.01], [868.7, 869.2, 14, 0.001], [869.4, 869.65, 27, 0.10], [869.7, 870, 14, 0.01]];
  function subOf(f, bw) {
    var lo = f - bw / 2000, hi = f + bw / 2000, i;
    if (hi < 863 || lo > 870) return { out: true };
    for (i = 0; i < SUB.length; i++) if (lo >= SUB[i][0] - 0.0005 && hi <= SUB[i][1] + 0.0005) return { lim: SUB[i][2], duty: SUB[i][3] };
    return { cross: true, duty: 0.001 };
  }
  function dutyOf(f, bw) { var b = subOf(f, bw); return b.out ? 1 : b.duty; }
  function mW(dbm) { var w = Math.pow(10, dbm / 10); return w >= 1000 ? (w / 1000).toFixed(2) + ' W' : w >= 100 ? Math.round(w / 10) * 10 + ' mW' : w >= 10 ? Math.round(w) + ' mW' : w.toFixed(1) + ' mW'; }
  function sameP(a, b) { return a.profile === b.profile && Math.abs(a.freq - b.freq) < 0.0005 && a.bw === b.bw && a.sf === b.sf && a.cr === b.cr && a.txOut === b.txOut && a.relay === b.relay; }
  function loadRadio() {
    api('/api/radio').then(function (d) { R.d = d; if (!R.form) R.form = JSON.parse(JSON.stringify(d.cur)); renderRadio(); schedRadio(); })
      .catch(function (e) { if (e.message !== 'login' && $('#rad')) $('#rad').innerHTML = '<p class="msg">' + esc(t('fail2') + e.message) + '</p>'; });
  }
  function schedRadio() {
    clearTimeout(S.radioT);
    S.radioT = setTimeout(function () {
      if (S.route !== 'radio' || !S.inApp) return;
      api('/api/radio').then(function (d) {
        var old = R.d, was = old && old.trial.on; R.d = d;
        var edited = R.form && old && !sameP(R.form, old.cur);
        if (was && !d.trial.on && d.trial.last && d.trial.last !== 'kept') { toast(t('revertedMsg') + d.trial.last); R.form = JSON.parse(JSON.stringify(d.cur)); renderRadio(); }
        else if (old && (!sameP(old.cur, d.cur) || old.on !== d.on || old.ok !== d.ok || old.paused !== d.paused)) {
          if (!edited) R.form = JSON.parse(JSON.stringify(d.cur));          // not touched here: show what the device has now
          if (!R.busy) { renderRadio(); if (edited) { var m = $('#rmsg'); if (m) m.textContent = t('changedElse'); } }
        } else updateTrial();
        schedRadio();
      }).catch(function () { schedRadio(); });
    }, R.d && R.d.trial.on ? 1000 : 5000);
  }
  function trialHtml(d) {
    if (!d.trial.on) return '';
    var left = Math.ceil(d.trial.left / 1000), p = Math.max(0, Math.min(100, d.trial.left / 600));
    return cc('trialbox hot', '<div class="trial-top"><b>' + esc(t('trial')) + '</b><span class="cd" id="tcd">' + left + ' s</span></div>' +
      '<div class="drain"><i id="tbar" style="width:' + p.toFixed(1) + '%"></i></div>' +
      '<div class="trial-bot"><span id="theard">' + d.trial.heard + ' ' + esc(t('heardSince')) + ' · ' + d.trial.rx + ' ' + esc(t('pktSince')) + '</span><span class="na">' + esc(t('trialH')) + '</span>' +
      '<span class="acts"><button class="btn solid" id="tkeep"><span>' + esc(t('keep')) + '</span></button><button class="btn quiet" id="trev"><span>' + esc(t('revert')) + '</span></button></span></div>');
  }
  function updateTrial() {
    var d = R.d, box = $('#trialslot'); if (!box || !d) return;
    if (!d.trial.on) { if (box.innerHTML) { box.innerHTML = ''; } return; }
    if (!$('#tcd')) { box.innerHTML = trialHtml(d); bindTrial(); return; }
    $('#tcd').textContent = Math.ceil(d.trial.left / 1000) + ' s';
    $('#tbar').style.width = Math.max(0, Math.min(100, d.trial.left / 600)).toFixed(1) + '%';
    $('#theard').textContent = d.trial.heard + ' ' + t('heardSince') + ' · ' + d.trial.rx + ' ' + t('pktSince');
  }
  function bindTrial() {
    var k = $('#tkeep'), r = $('#trev');
    var late = function (e) { var d = e.data || {}; if (d.cur) { R.d = d; R.form = JSON.parse(JSON.stringify(d.cur)); renderRadio(); } toast(e.message); };
    if (k) k.addEventListener('click', function () { k.disabled = true; api('/api/radio/keep', {}).then(function (d) { R.d = d; toast(t('kept')); updateTrial(); }).catch(late); });
    if (r) r.addEventListener('click', function () { r.disabled = true; api('/api/radio/revert', {}).then(function (d) { R.d = d; R.form = JSON.parse(JSON.stringify(d.cur)); renderRadio(); }).catch(late); });
  }
  function estRow(label, a, b, better) {
    return '<tr><th>' + esc(label) + '</th><td>' + a + '</td><td class="' + (better == null ? '' : better ? 'up' : 'down') + '">' + b + '</td></tr>';
  }
  function estimates(cur, f, pre) {
    var L = 60;            // bytes of a short text message with the mesh header
    var a0 = airMs(L, cur.sf, cur.bw, cur.cr, pre), a1 = airMs(L, f.sf, f.bw, f.cr, pre);
    var s0 = sensOf(cur.sf, cur.bw), s1 = sensOf(f.sf, f.bw), b0 = cur.txOut - s0, b1 = f.txOut - s1;
    var h0 = Math.floor(3600000 * dutyOf(cur.freq, cur.bw) / a0), h1 = Math.floor(3600000 * dutyOf(f.freq, f.bw) / a1);
    var rf = Math.pow(10, (b1 - b0) / 20);
    var fmtA = function (x) { return x >= 1000 ? (x / 1000).toFixed(2) + ' s' : Math.round(x) + ' ms'; };
    return '<table class="est"><thead><tr><th></th><th>' + esc(t('now')) + '</th><th>' + esc(t('neu')) + '</th></tr></thead><tbody>' +
      estRow(t('airMsg'), fmtA(a0), fmtA(a1), a1 === a0 ? null : a1 < a0) +
      estRow(t('sens'), s0.toFixed(1) + ' dBm', s1.toFixed(1) + ' dBm', s1 === s0 ? null : s1 < s0) +
      estRow(t('budget'), b0.toFixed(1) + ' dB', b1.toFixed(1) + ' dB', b1 === b0 ? null : b1 > b0) +
      estRow(t('perHour'), String(h0), String(h1), h1 === h0 ? null : h1 > h0) +
      estRow(t('range'), '×1.0', '×' + rf.toFixed(rf < 10 ? 2 : 1), Math.abs(rf - 1) < 0.005 ? null : rf > 1) +
      '</tbody></table>';
  }
  function legalLine(f) {
    var b = subOf(f.freq, f.bw);
    if (b.out) return '<span class="warn">' + esc(t('legalOut')) + '</span>';
    if (b.cross) return '<span class="warn">' + esc(t('legalCross')) + '</span>';
    var over = f.txOut > b.lim;
    return '<span class="' + (over ? 'warn' : '') + '">' + esc(t('legal')) + b.lim + ' dBm ERP (' + mW(b.lim) + ') \u00b7 ' + esc(t('duty')) + ' ' + (b.duty * 100) + '%</span><br>' + esc(t('erpNote'));
  }
  function renderRadio() {
    var box = $('#rad'), d = R.d, f = R.form; if (!box || !d || !f) return;
    var segs = function (k, opts) { return '<div class="seg" role="group">' + opts.map(function (o) { return '<button type="button" data-rk="' + k + '" data-v="' + o[0] + '" aria-pressed="' + (String(o[0]) === String(f[k])) + '">' + esc(o[1]) + '</button>'; }).join('') + '</div>'; };
    var changed = !sameP(f, d.cur);
    var h = '<div id="trialslot">' + trialHtml(d) + '</div>';
    if (d.paused) h += cc('alert', '<b>EW</b><span>' + esc(t('pausedNote')) + '</span>');
    h += cc('sect', row('loraOn', t('loraOn'), t('loraOnH'), (d.on ? (d.ok ? '<span class="chip">' + esc(t('on')) + '</span>' : '<span class="chip warn">' + esc(t('fail')) + '</span>') : '') + sw('loraOn', d.on, t('loraOn'))));
    h += cc('sect', '<h3>' + esc(t('prof')) + '</h3><div class="row"><div class="lab"><span>' + esc(t('profH')) + '</span></div><div class="ctl">' +
      '<div class="seg" role="group">' + d.profiles.map(function (p, i) { return '<button type="button" data-prof="' + i + '" aria-pressed="' + (f.profile === i) + '">' + esc(p.name) + '</button>'; }).join('') + '</div></div></div>');
    var pwPct = (f.txOut - d.txMin) * 100 / (d.txMax - d.txMin);
    h += '<div class="radgrid">' + cc('sect', '<h3>' + esc(t('link')) + '</h3>' +
      row('freq', t('freqL'), t('freqH'), '<input class="field num" id="rfreq" type="number" inputmode="decimal" min="850" max="930" step="0.025" value="' + (+f.freq).toFixed(3) + '" aria-label="' + esc(t('freqL')) + '"><span class="unit">MHz</span>') +
      row('bw', t('bwL'), '', segs('bw', [[62.5, '62.5'], [125, '125'], [250, '250'], [500, '500 kHz']])) +
      row('sf', t('sfL'), t('sfH'), segs('sf', [[7, '7'], [8, '8'], [9, '9'], [10, '10'], [11, '11'], [12, '12']])) +
      row('cr', t('crL'), t('crH'), segs('cr', [[5, '4/5'], [6, '4/6'], [7, '4/7'], [8, '4/8']])) +
      row('txOut', t('pwL'), t('pwH'), '<input type="range" id="rtx" min="' + d.txMin + '" max="' + d.txMax + '" value="' + f.txOut + '" style="--p:' + pwPct + '%" aria-label="' + esc(t('pwL')) + '"><span class="rv wide" id="rtxv">' + f.txOut + ' dBm · ' + mW(f.txOut) + '</span>') +
      '<div class="msg" id="legal">' + legalLine(f) + '</div>' +
      (f.profile === d.relayProfile ? row('relay', t('relayL'), t('relayH'), sw('relay', f.relay, t('relayL'))) : '')) +
      cc('sect estbox', '<h3>' + esc(t('est')) + '</h3><div id="est">' + estimates(d.cur, f, d.preamble) + '</div><div class="msg" style="color:var(--trace)">' + esc(t('estH')) + '</div>') + '</div>';
    h += '<div class="applybar"><button class="btn solid" id="rapply"' + (changed ? '' : ' disabled') + '><span>' + esc(d.on && d.ok ? t('apply') : t('save')) + '</span></button>' +
      '<button class="btn quiet" id="rdisc"' + (changed ? '' : ' disabled') + '><span>' + esc(t('discard')) + '</span></button><span class="msg" id="rmsg">' + (changed ? '' : esc(t('noChange'))) + '</span></div>';
    var sy = window.scrollY; box.innerHTML = h; window.scrollTo(0, sy);
    bindTrial();
    box.querySelectorAll('[data-prof]').forEach(function (b) {
      b.addEventListener('click', function () { var p = d.profiles[+b.getAttribute('data-prof')]; f.profile = p.profile; f.freq = p.freq; f.bw = p.bw; f.sf = p.sf; f.cr = p.cr; f.sync = p.sync; if (f.profile !== d.relayProfile) f.relay = false; renderRadio(); });
    });
    box.querySelectorAll('[data-rk]').forEach(function (b) {
      b.addEventListener('click', function () { f[b.getAttribute('data-rk')] = +b.getAttribute('data-v'); renderRadio(); });
    });
    var fr = $('#rfreq');
    fr.addEventListener('change', function () { var v = parseFloat(fr.value); if (v >= 850 && v <= 930) { f.freq = Math.round(v * 1000) / 1000; renderRadio(); } else fr.value = (+f.freq).toFixed(3); });
    var tx = $('#rtx');
    tx.addEventListener('input', function () {
      f.txOut = +tx.value; tx.style.setProperty('--p', ((f.txOut - d.txMin) * 100 / (d.txMax - d.txMin)) + '%');
      $('#rtxv').textContent = f.txOut + ' dBm · ' + mW(f.txOut); $('#legal').innerHTML = legalLine(f); $('#est').innerHTML = estimates(d.cur, f, d.preamble);
      var ch = !sameP(f, d.cur); $('#rapply').disabled = !ch; $('#rdisc').disabled = !ch; $('#rmsg').textContent = ch ? '' : t('noChange');
    });
    var rl = box.querySelector('input[data-k=relay]'); if (rl) rl.addEventListener('change', function () { f.relay = rl.checked; renderRadio(); });
    box.querySelector('input[data-k=loraOn]').addEventListener('change', function (e) {
      api('/api/radio/enable', { on: e.target.checked }).then(function (nd) { R.d = nd; flash('loraOn', true); renderRadio(); }).catch(function (er) { e.target.checked = !e.target.checked; flash('loraOn', false, er.message); });
    });
    $('#rdisc').addEventListener('click', function () { R.form = JSON.parse(JSON.stringify(R.d.cur)); renderRadio(); });
    if (R.busy) $('#rapply').disabled = true;
    $('#rapply').addEventListener('click', function () {
      if (R.busy) return;
      var b = $('#rapply'); b.disabled = true; R.busy = true;
      var live = R.d.on && R.d.ok;
      api('/api/radio/try', { profile: f.profile, freq: f.freq, bw: f.bw, sf: f.sf, cr: f.cr, txOut: f.txOut, relay: f.relay }).then(function (nd) {
        R.busy = false; R.d = nd; R.form = JSON.parse(JSON.stringify(nd.cur)); renderRadio(); schedRadio();
        if (nd.trial.on) window.scrollTo({ top: 0, behavior: 'smooth' });       // the countdown is at the top
        if (!live) toast(t('offSaved'));
      }).catch(function (er) { R.busy = false; var bb = $('#rapply'); if (bb) bb.disabled = false; var mm = $('#rmsg'); if (mm) { mm.textContent = t('fail2') + er.message; mm.className = 'msg'; } });
    });
  }
  // ------------------------------------------------------------------ shared: downloads, two-tap buttons, uploads
  function saveBlob(blob, name) {
    var a = document.createElement('a'); a.href = URL.createObjectURL(blob); a.download = name;
    document.body.appendChild(a); a.click(); setTimeout(function () { URL.revokeObjectURL(a.href); a.remove(); }, 1500);
  }
  function download(path, fallback) {                    // fetch -> file, so a lost login or an error is shown, not saved
    return fetch(path, { credentials: 'same-origin', cache: 'no-store' }).then(function (r) {
      if (r.status === 401) { showLogin(t('loggedOut')); throw new Error('login'); }
      if (!r.ok) return r.json().catch(function () { return {}; }).then(function (j) { throw new Error(j.error || ('HTTP ' + r.status)); });
      var cd = r.headers.get('Content-Disposition') || '', m = /filename="([^"]+)"/.exec(cd);
      return r.blob().then(function (b) { saveBlob(b, m ? m[1] : fallback); });
    });
  }
  function twoTap(btn, armTxt, go) {                     // a destructive button: the first tap arms it for 3 s
    var label = btn.firstChild.textContent, armed = 0;
    btn.addEventListener('click', function () {
      if (Date.now() - armed > 3000) {
        armed = Date.now(); btn.firstChild.textContent = armTxt; btn.classList.add('armed');
        setTimeout(function () { if (btn.isConnected && Date.now() - armed >= 2900) { btn.firstChild.textContent = label; btn.classList.remove('armed'); } }, 3000);
        return;
      }
      armed = 0; btn.classList.remove('armed'); btn.firstChild.textContent = label; go();
    });
  }
  // raw upload with progress (fetch cannot report upload progress)
  function upload(path, file, onProg) {
    var x = new XMLHttpRequest();
    var p = new Promise(function (res, rej) {
      x.open('POST', path); x.setRequestHeader('X-SICH', '1'); x.setRequestHeader('Content-Type', 'application/octet-stream');
      x.upload.onprogress = function (e) { if (e.lengthComputable) onProg(e.loaded / e.total); };
      x.onload = function () {
        var j = {}; try { j = JSON.parse(x.responseText || '{}'); } catch (e) { }
        if (x.status === 401) { showLogin(t('loggedOut')); return rej(new Error('login')); }
        if (x.status >= 200 && x.status < 300 && j.ok !== false) res(j);
        else { var er = new Error(j.error || ('HTTP ' + x.status)); er.data = j; er.status = x.status; rej(er); }
      };
      x.onerror = function () { rej(new Error(t('upBroke'))); };
      x.onabort = function () { rej(new Error(t('cancelled'))); };
      x.send(file);
    });
    p.xhr = x;
    return p;
  }
  function progBar(id, label) {
    return '<div class="upbox" id="' + id + '"><div class="mrow"><span class="ul">' + esc(label) + '</span><b class="up">0%</b></div><div class="track"><i style="width:0%"></i></div></div>';
  }
  function setProg(id, f, label) {
    var b = $('#' + id); if (!b) return;
    var p = Math.max(0, Math.min(100, f * 100));
    b.querySelector('.track i').style.width = p.toFixed(1) + '%'; b.querySelector('.up').textContent = Math.floor(p) + '%';
    if (label) b.querySelector('.ul').textContent = label;
  }
  function fmtDay(u) { if (!u) return '–'; var d = new Date(u * 1000), p = function (n) { return ('0' + n).slice(-2); }; return d.getFullYear() + '-' + p(d.getMonth() + 1) + '-' + p(d.getDate()); }
  function fmtStamp(u) { if (!u) return '–'; var d = new Date(u * 1000), p = function (n) { return ('0' + n).slice(-2); }; return fmtDay(u) + ' ' + p(d.getHours()) + ':' + p(d.getMinutes()); }

  // ------------------------------------------------------------------ FILES

  // ------------------------------------------------------------------ NAVIGATION · LORA MONITOR · ALL MESSAGES · DIAGNOSTICS
  // the device's NAV, LORA, ALL MESSAGES and SETTINGS > DEVICE screens, read from /api/nav, /monitor, /feed, /diag
  var NV = { d: null, nodes: null, t: 0, tn: 0, rng: 0 }, MO = { d: null, t: 0, paused: false, seen: 0 }, FD = { d: null, t: 0 }, DG = { d: null, t: 0 };
  function stopPages() { clearInterval(O.t); clearInterval(NV.t); clearInterval(NV.tn); clearInterval(MO.t); clearInterval(FD.t); clearInterval(DG.t); }
  function every(ms, route, fn) { return setInterval(function () { if (S.route !== route || document.visibilityState !== 'visible') return; fn(); }, ms); }
  function errBox(id, e) { var b = $(id); if (b && e && e.message !== 'login') b.innerHTML = cc('sect', '<p class="msg">' + esc(t('fail2') + e.message) + '</p>'); }
  function post(path, body, okMsg, after) {
    return api(path, body || {}).then(function (d) { if (okMsg) toast(okMsg); if (after) after(d); return d; })
      .catch(function (e) { if (e.message !== 'login') toast(t('fail2') + e.message); });
  }

  // ---- NAVIGATION
  function openNav() {
    var saved = +(localGet('sich.rng') || 0); NV.rng = [0, 1, 5, 20, 100].indexOf(saved) >= 0 ? saved : 0;
    $('#main').innerHTML = head('nav', 'navSub') + '<div class="grid navgrid"><div id="nv-c"></div><div id="nv-l"></div><div id="nv-r" class="wide"></div></div>';
    loadNav(); loadNavNodes();
    NV.t = every(1000, 'nav', loadNav);
    NV.tn = every(4000, 'nav', loadNavNodes);
  }
  function localGet(k) { try { return localStorage.getItem(k); } catch (e) { return null; } }
  function localSet(k, v) { try { localStorage.setItem(k, v); } catch (e) { } }
  function loadNav() { return api('/api/nav').then(function (d) { NV.d = d; renderNav(); }).catch(function (e) { errBox('#nv-c', e); }); }
  function loadNavNodes() { return api('/api/nodes').then(function (d) { NV.nodes = d; renderRadar(); }).catch(function () { }); }
  function rose(h) {
    var W = 220, c = W / 2, R = 92, rot = h == null ? 0 : -h, ticks = '', labels = '';
    for (var a = 0; a < 360; a += 15) {
      var big = a % 90 === 0, mid = a % 45 === 0, r1 = R - (big ? 14 : mid ? 10 : 5), rad = (a + rot) * Math.PI / 180;
      ticks += '<line x1="' + (c + Math.sin(rad) * R).toFixed(1) + '" y1="' + (c - Math.cos(rad) * R).toFixed(1) + '" x2="' + (c + Math.sin(rad) * r1).toFixed(1) + '" y2="' + (c - Math.cos(rad) * r1).toFixed(1) + '" class="' + (big ? 'tk big' : 'tk') + '"/>';
    }
    var names = L() === 'uk' ? ['Пн', 'Сх', 'Пд', 'Зх'] : ['N', 'E', 'S', 'W'];
    for (var i = 0; i < 4; i++) {
      var rr = (i * 90 + rot) * Math.PI / 180, x = c + Math.sin(rr) * (R - 28), y = c - Math.cos(rr) * (R - 28);
      labels += '<text x="' + x.toFixed(1) + '" y="' + (y + 5).toFixed(1) + '" class="' + (i === 0 ? 'cn north' : 'cn') + '">' + names[i] + '</text>';
    }
    return '<svg class="rose" viewBox="0 0 ' + W + ' ' + W + '" role="img" aria-label="' + esc(t('hdg') + ' ' + (h == null ? '–' : h + '°')) + '">' +
      '<circle cx="' + c + '" cy="' + c + '" r="' + R + '" class="ring"/>' + ticks + labels +
      '<polygon points="' + c + ',8 ' + (c - 8) + ',24 ' + (c + 8) + ',24" class="lub"/><line x1="' + c + '" y1="24" x2="' + c + '" y2="' + c + '" class="needle"/><circle cx="' + c + '" cy="' + c + '" r="4" class="hub"/></svg>';
  }
  function cardinal(h) {
    var en = ['N', 'NE', 'E', 'SE', 'S', 'SW', 'W', 'NW'], uk = ['Пн', 'ПнСх', 'Сх', 'ПдСх', 'Пд', 'ПдЗх', 'Зх', 'ПнЗх'];
    return (L() === 'uk' ? uk : en)[Math.round(h / 45) % 8];
  }
  function renderNav() {
    var d = NV.d; if (!d || S.route !== 'nav') return;
    var c = d.compass || {}, cb = $('#nv-c');
    if (cb) {
      var body;
      if (!c.ok) body = '<p class="na">' + esc(t('noCmp')) + '</p><div class="act"><button class="btn" id="nv-retry"><span>' + esc(t('cmpRetry')) + '</span></button></div>';
      else {
        var h = c.hdg;
        body = '<div class="cmpwrap">' + rose(h) + '<div class="cmpv"><div class="deg">' + (h == null ? '–' : ('00' + h).slice(-3) + '°') + '</div><div class="card">' + (h == null ? esc(t('calWait')) : esc(cardinal(h))) + '</div>' +
          kv([[t('chipL'), esc(c.chip)], [t('hdg'), h == null ? na() : h + '°']]) + '</div></div>' +
          '<p class="note">' + esc(t('calHow')) + '</p><div class="act"><button class="btn" id="nv-cal"><span>' + esc(t('calBtn')) + '</span></button></div>';
      }
      cb.innerHTML = cc('plate', '<h3>' + esc(t('cmp')) + (c.ok ? chip(c.cal, t('calOk'), t('calNo')) : chip(false, '', t('none'))) + '</h3>' + body);
      var b = $('#nv-cal'); if (b) b.addEventListener('click', function () { post('/api/nav/cal', {}, t('calDone'), function (x) { NV.d = x; renderNav(); }); });
      b = $('#nv-retry'); if (b) b.addEventListener('click', function () { post('/api/compass/retry', {}, null, function () { loadNav(); }); });
    }
    var g = d.gps || {}, lb = $('#nv-l');
    if (lb) {
      var rows = [], ll = null;
      if (g.fix) { ll = [g.lat, g.lon]; rows.push([t('pos'), '<span class="coords">' + fmtLL(g.lat, g.lon) + '</span>', true]); rows.push([t('alt'), g.alt + ' m']); rows.push([t('speed'), (+g.spd).toFixed(1) + ' km/h']); }
      else if (g.last) { ll = [g.last.lat, g.last.lon]; rows.push([t('lastFix'), '<span class="coords">' + fmtLL(g.last.lat, g.last.lon) + '</span>']); }
      else rows.push([t('pos'), na(t('noData'))]);
      rows.push([t('sats'), String(g.sats || 0)]);
      rows.push([t('time'), g.time ? esc(g.time) + ' · UTC' + (g.tz >= 0 ? '+' : '') + g.tz : na(t('noTime'))]);
      rows.push([t('share'), esc(d.share ? t('on') : t('off'))]);
      lb.innerHTML = cc('plate', '<h3>' + esc(t('loc')) + (g.on ? chip(true, g.fix ? t('fix') : t('search'), '') : chip(false, '', t('off'))) + '</h3>' + kv(rows) + (g.on ? skyBars(g) : '') +
        '<div class="act">' + (ll ? '<button class="btn" id="nv-copy"><span>' + esc(t('copy')) + '</span></button><a class="btn quiet" href="#/map"><span>' + esc(t('onMap')) + '</span></a>' : '') +
        '<button class="btn" id="nv-send"' + (g.fix && d.share && d.radio ? '' : ' disabled') + '><span>' + esc(t('sendPos')) + '</span></button></div>');
      var cp = $('#nv-copy'); if (cp) cp.addEventListener('click', function () {
        var s = ll[0].toFixed(6) + ', ' + ll[1].toFixed(6);
        (navigator.clipboard ? navigator.clipboard.writeText(s) : Promise.reject()).then(function () { toast(t('copied') + ' ' + s); }).catch(function () { toast(s); });
      });
      var sp = $('#nv-send'); if (sp) sp.addEventListener('click', function () { post('/api/nav/announce', {}, t('posSent')); });
    }
    renderRadar();
  }
  // the satellites in view: one bar per satellite, its signal (dB-Hz, 0..50); bright = used in the fix
  function skyBars(g) {
    var k = (g.sky || []).slice(0, 24), used = k.filter(function (x) { return x.u; }).length, heard = k.filter(function (x) { return x.n >= 0; }).length;
    var head = '<div class="skyhd"><b>' + esc(t('skyL')) + '</b><span>' + used + ' ' + esc(t('inFix')) + ' · ' + heard + ' ' + esc(t('heard')) + ' · ' + (g.sky || []).length + ' ' + esc(t('inView')) +
      (g.fixType >= 2 ? ' · ' + (g.fixType === 3 ? '3D' : '2D') + (g.hdop ? ' HDOP ' + (+g.hdop).toFixed(1) : '') : '') + '</span></div>';
    if (!k.length) return head + '<p class="na">' + esc(t('skyNone')) + '</p>';
    var W = 300, H = 120, B = 86, HM = 66, cw = Math.min(25, W / k.length), bw = Math.max(4, Math.min(16, cw - 3));
    var svg = '<svg class="sky" viewBox="0 0 ' + W + ' ' + H + '" role="img" aria-label="' + esc(t('skyL')) + '"><line x1="0" y1="' + (B + .5) + '" x2="' + W + '" y2="' + (B + .5) + '" class="ax"/>';
    k.forEach(function (x, i) {
      var cx = i * cw + cw / 2, cls = x.u ? 'u' : 'h';
      if (x.n >= 0) { var h = Math.max(2, Math.min(50, x.n) * HM / 50);
        svg += '<rect x="' + (cx - bw / 2).toFixed(1) + '" y="' + (B - h).toFixed(1) + '" width="' + bw + '" height="' + h.toFixed(1) + '" class="' + cls + '"><title>' + esc(x.s + x.p + ' · ' + x.n + ' dB-Hz · el ' + x.e + '° az ' + x.a + '°') + '</title></rect>' +
          '<text x="' + cx.toFixed(1) + '" y="' + (B - h - 3).toFixed(1) + '" class="sv ' + cls + '">' + x.n + '</text>'; }
      else svg += '<line x1="' + (cx - bw / 2).toFixed(1) + '" y1="' + B + '" x2="' + (cx + bw / 2).toFixed(1) + '" y2="' + B + '" class="ax"/>';
      svg += '<text x="' + cx.toFixed(1) + '" y="' + (B + 13) + '" class="sl ' + cls + '">' + esc(x.s) + '</text><text x="' + cx.toFixed(1) + '" y="' + (B + 25) + '" class="sl ' + cls + '">' + x.p + '</text>';
    });
    return head + svg + '</svg><p class="note">' + esc(t('skyH')) + ' · G GPS · R GLONASS · E Galileo · C BeiDou · J QZSS</p>';
  }
  function renderRadar() {
    var box = $('#nv-r'), d = NV.d; if (!box || !d || S.route !== 'nav') return;
    var nodes = (NV.nodes && NV.nodes.nodes || []).filter(function (n) { return n.dist != null; }).sort(function (a, b) { return a.dist - b.dist; });
    var own = (d.gps && (d.gps.fix || d.gps.last));
    var seg = '<div class="seg rngseg" role="group" aria-label="' + esc(t('rng')) + '">' + [0, 1, 5, 20, 100].map(function (k) {
      return '<button type="button" data-rng="' + k + '" aria-pressed="' + (NV.rng === k) + '">' + (k ? k + ' km' : esc(t('auto'))) + '</button>'; }).join('') + '</div>';
    var inner;
    if (!own) inner = '<p class="na">' + esc(t('noRadarPos')) + '</p>';
    else {
      var maxD = nodes.length ? nodes[nodes.length - 1].dist : 1000;
      var R = NV.rng ? NV.rng * 1000 : [500, 1000, 2000, 5000, 10000, 20000, 50000, 100000, 500000].filter(function (x) { return x >= maxD; })[0] || 1000000;
      var W = 300, c = W / 2, rr = 132, svg = '<svg class="radar" viewBox="0 0 ' + W + ' ' + W + '" role="img" aria-label="' + esc(t('radar')) + '">';
      for (var i = 1; i <= 4; i++) svg += '<circle cx="' + c + '" cy="' + c + '" r="' + (rr * i / 4).toFixed(1) + '" class="rg"/>';
      svg += '<line x1="' + c + '" y1="' + (c - rr) + '" x2="' + c + '" y2="' + (c + rr) + '" class="ax"/><line x1="' + (c - rr) + '" y1="' + c + '" x2="' + (c + rr) + '" y2="' + c + '" class="ax"/>';
      svg += '<text x="' + c + '" y="' + (c - rr - 4) + '" class="cn north">' + (L() === 'uk' ? 'Пн' : 'N') + '</text>';
      svg += '<text x="' + (c + rr * 0.72) + '" y="' + (c - rr * 0.72) + '" class="rl">' + esc(fmtDist(R)) + '</text>';
      var hdg = d.compass && d.compass.hdg;
      if (hdg != null) { var hr = hdg * Math.PI / 180; svg += '<line x1="' + c + '" y1="' + c + '" x2="' + (c + Math.sin(hr) * rr).toFixed(1) + '" y2="' + (c - Math.cos(hr) * rr).toFixed(1) + '" class="hd"/>'; }
      var out = 0;
      nodes.forEach(function (n) {
        if (n.dist > R) { out++; return; }
        var a = n.brg * Math.PI / 180, q = n.dist / R * rr, x = c + Math.sin(a) * q, y = c - Math.cos(a) * q, live = n.age < 120;
        svg += '<a href="#/nodes/' + esc(n.id) + '"><circle cx="' + x.toFixed(1) + '" cy="' + y.toFixed(1) + '" r="5" class="nd' + (live ? ' live' : '') + '"/><text x="' + (x + 8).toFixed(1) + '" y="' + (y + 4).toFixed(1) + '" class="nl">' + esc(n.short || n.name).slice(0, 10) + '</text></a>';
      });
      svg += '<rect x="' + (c - 4) + '" y="' + (c - 4) + '" width="8" height="8" class="me"/></svg>';
      var list = nodes.length ? '<table class="ntable"><tbody>' + nodes.slice(0, 12).map(function (n) {
        return '<tr data-id="' + esc(n.id) + '" tabindex="0"><td><b>' + esc(n.name) + '</b><span class="sub">' + esc(n.id) + ' · ' + esc(ago(n.age)) + '</span></td><td>' + fmtDist(n.dist) + '</td><td><i class="arr" style="transform:rotate(' + n.brg + 'deg)">↑</i> ' + n.brg + '° ' + esc(cardinal(n.brg)) + '</td></tr>';
      }).join('') + '</tbody></table>' : '<p class="na">' + esc(t('noRadarNodes')) + '</p>';
      inner = '<div class="radarwrap">' + svg + '<div class="rlist">' + list + (out ? '<p class="na">' + out + ' ' + esc(t('outside')) + '</p>' : '') + '</div></div>';
    }
    box.innerHTML = cc('plate', '<h3>' + esc(t('radar')) + '<span class="chip">' + esc(t('northUp')) + '</span></h3>' + seg + inner);
    box.querySelectorAll('[data-rng]').forEach(function (b) { b.addEventListener('click', function () { NV.rng = +b.getAttribute('data-rng'); localSet('sich.rng', NV.rng); renderRadar(); }); });
    box.querySelectorAll('tr[data-id]').forEach(function (r) { r.addEventListener('click', function () { location.hash = '#/nodes/' + r.getAttribute('data-id'); }); });
  }

  // ---- LORA MONITOR
  function openMonitor() {
    MO.seen = 0;
    $('#main').innerHTML = head('monitor', 'monitorSub') + '<div id="mo"></div>';
    loadMonitor(); MO.t = every(2000, 'monitor', function () { if (!MO.paused) loadMonitor(); });
  }
  function loadMonitor() { return api('/api/monitor').then(function (d) { var prev = MO.d ? MO.seen : 0; MO.d = d; renderMonitor(prev); }).catch(function (e) { errBox('#mo', e); }); }
  function renderMonitor(prev) {
    var box = $('#mo'), d = MO.d; if (!box || !d) return;
    var r = d.radio, airP = d.airLimit ? d.airUsed * 100 / d.airLimit : 0;
    var top = cc('plate', '<h3>' + esc(t('lora')) + chip(r.ok, t('on'), r.on ? t('fail') : t('off')) + '</h3>' + kv([
      [t('freq'), fmtMHz(r.freq) + ' MHz', true], ['SF / ' + t('bw') + ' / CR', 'SF' + r.sf + ' / ' + (+r.bw) + ' kHz / 4/' + r.cr], [t('tx'), r.tx + ' dBm'],
      [t('rxL'), String(d.rx), true], [t('crcL'), String(d.crc)], [t('heard'), String(d.heard15)]]) +
      meter(t('air'), d.airUsed, d.airLimit, (d.airUsed / 1000).toFixed(1) + ' / ' + Math.round(d.airLimit / 1000) + ' s · ' + airP.toFixed(0) + '%') +
      '<div class="act"><button class="btn" id="mo-p" aria-pressed="' + MO.paused + '"><span>' + esc(MO.paused ? t('resume') : t('pause')) + '</span></button><a class="btn quiet" href="#/radio"><span>' + esc(t('toRadio')) + '</span></a></div>');
    var tab;
    if (!r.on || !r.ok) tab = cc('sect', '<p class="empty">' + esc(!r.on ? t('radioOffH') : t('radioFailH') + (r.why || '')) + '</p>');
    else if (!d.pkts.length) tab = cc('sect', '<p class="empty">' + esc(t('noPkts')) + '</p>');
    else tab = cc('sect', '<table class="ntable mon"><thead><tr><th scope="col"><span>' + esc(t('ageCol')) + '</span></th><th scope="col"><span>' + esc(t('fromCol')) + '</span></th><th scope="col"><span>' + esc(t('toCol')) +
      '</span></th><th scope="col"><span>' + esc(t('typeCol')) + '</span></th><th scope="col"><span>RSSI / SNR</span></th><th scope="col"><span>' + esc(t('hopsCol')) + '</span></th><th scope="col"><span>' + esc(t('lenCol')) + '</span></th></tr></thead><tbody>' +
      d.pkts.map(function (k) {
        var fresh = prev && k.seq > prev;
        return '<tr class="' + (fresh ? 'fresh' : '') + (k.crc ? '' : ' bad') + '"' + (k.from ? ' data-id="' + esc(k.from) + '" tabindex="0"' : '') + '><td>' + esc(ago(k.age)) + '</td>' +
          '<td>' + (k.from ? '<b>' + esc(k.name) + '</b><span class="sub">' + esc(k.from) + '</span>' : '<span class="na">?</span>') + '</td>' +
          '<td>' + (k.to ? esc(k.to === 'all' ? t('allL') : k.to) : '<span class="na">–</span>') + '</td>' +
          '<td>' + (k.crc ? esc(k.type) : '<span class="bad">' + esc(t('crcBad')) + '</span>') + (k.port != null ? '<span class="sub">port ' + k.port + '</span>' : '') + '</td>' +
          '<td>' + sigBars(k.rssi) + ' ' + k.rssi + '<span class="sub">SNR ' + (+k.snr).toFixed(1) + '</span></td>' +
          '<td>' + (k.hops == null ? '<span class="na">?</span>' : k.hops) + (k.hopLimit != null && k.from ? '<span class="sub">/ ' + k.hopLimit + '</span>' : '') + '</td><td>' + k.len + '</td></tr>';
      }).join('') + '</tbody></table>');
    box.innerHTML = '<div class="grid mongrid">' + top + '</div>' + tab;
    if (d.pkts.length) MO.seen = d.pkts[0].seq;
    $('#mo-p').addEventListener('click', function () { MO.paused = !MO.paused; renderMonitor(0); });
    box.querySelectorAll('tr[data-id]').forEach(function (tr) { tr.addEventListener('click', function () { location.hash = '#/nodes/' + tr.getAttribute('data-id'); }); });
  }

  // ---- ALL MESSAGES
  function openFeed() {
    $('#main').innerHTML = head('feed', 'feedSub') + '<div id="fd"></div>';
    post('/api/feed/read', {}, null, function (d) { FD.d = d; renderFeed(); badge(); }).then(function (d) { if (!d) loadFeed(); });
    FD.t = every(4000, 'feed', loadFeed);
  }
  function badge() { if (S.status && S.status.lora) { api('/api/status').then(onStatus).catch(function () { }); } }
  function loadFeed() { return api('/api/feed').then(function (d) { FD.d = d; renderFeed(); }).catch(function (e) { errBox('#fd', e); }); }
  function renderFeed() {
    var box = $('#fd'), d = FD.d; if (!box || !d) return;
    if (!d.msgs.length) { box.innerHTML = cc('sect', '<p class="empty">' + esc(t('noFeed')) + '</p>'); return; }
    box.innerHTML = '<p class="na fcount">' + d.count + ' ' + esc(t('msgsL')) + '</p>' + cc('sect', '<ol class="feed">' + d.msgs.map(function (m) {
      return '<li><div class="fh"><a href="#/nodes/' + esc(m.from) + '"><b>' + esc(m.name) + '</b></a><span class="sub">' + esc(m.from) + '</span><span class="fs">' + sigBars(m.rssi) + ' ' + m.rssi + ' dBm · ' + (m.snr >= 0 ? '+' : '') + m.snr + ' dB</span></div>' +
        '<div class="ft">' + esc(m.text) + '</div><a class="frep" href="#/chat/' + encodeURIComponent(m.from) + '">' + esc(t('reply')) + ' ›</a></li>';
    }).join('') + '</ol>');
  }

  // ---- DIAGNOSTICS
  function openDiag() {
    $('#main').innerHTML = head('diag', 'diagSub') + '<div id="dg"></div>';
    loadDiag(); DG.t = every(5000, 'diag', loadDiag);
  }
  function loadDiag() { return api('/api/diag').then(function (d) { DG.d = d; renderDiag(); }).catch(function (e) { errBox('#dg', e); }); }
  function partState(p) { return /^\d+$/.test(p.state) ? p.state + ' ' + t('sats') : T[L()]['s_' + p.state] ? t('s_' + p.state) : p.state; }
  function renderDiag() {
    var box = $('#dg'), d = DG.d; if (!box || !d) return;
    var parts = cc('plate wide', '<h3>' + esc(t('parts')) + '</h3><table class="ntable diag"><tbody>' + d.parts.map(function (p) {
      return '<tr class="' + (p.ok ? '' : 'stale') + '"><td><b>' + esc(t('p_' + p.k)) + '</b></td><td>' + esc(p.model) + '</td><td class="st">' + chip(p.ok, partState(p), partState(p)) + '</td></tr>';
    }).join('') + '</tbody></table>' + kv([[t('i2cL'), d.i2c ? '<span class="coords">' + esc(d.i2c) + '</span>' : na(t('i2cNone'))]]) +
      (d.parts.some(function (p) { return p.k === 'compass' && !p.ok; }) ? '<div class="act"><button class="btn" id="dg-cmp"><span>' + esc(t('cmpRetry')) + '</span></button></div>' : ''));
    var lr = cc('plate', '<h3>' + esc(t('lastR')) + chip(!d.lastRestart, t('ok'), '!', !!d.lastRestart) + '</h3>' +
      kv([[t('lastR').toLowerCase(), d.lastRestart ? '<b class="bad">' + esc(d.lastRestart) + '</b>' : esc(t('normal'))]]) +
      (d.dump ? '<div class="dump"><div class="na">' + esc(t('dumpL')) + '</div><code>' + esc(d.dump.where) + '</code><code>' + esc(d.dump.trace) + '</code><p class="note">' + esc(t('dumpH')) + '</p></div>' : ''));
    var mem = cc('plate', '<h3>' + esc(t('mem')) + '</h3>' + kv([
      [t('heap'), fmtBytes(d.heap), true], [t('heapMin'), fmtBytes(d.heapMin)], [t('block'), fmtBytes(d.internalBlock)]]) +
      meter(t('psram'), d.psramTotal - d.psram, d.psramTotal, fmtBytes(d.psram) + ' / ' + fmtBytes(d.psramTotal)));
    var sys = cc('plate', '<h3>' + esc(t('sys')) + '</h3>' + kv([
      [t('cpu'), esc(d.chip) + ' rev ' + d.chipRev + ' · ' + d.mhz + ' MHz'], [t('fw'), esc(d.fw)], [t('built'), esc(d.built)], [t('up'), fmtDur(d.uptime)]]));
    var cl = (d.captive || []).slice().reverse();
    var hs = cc('plate wide', '<h3>' + esc(t('hsLog')) + '</h3><p class="note">' + esc(t('hsH')) + '</p>' +
      (cl.length ? '<table class="ntable hslog"><tbody>' + cl.map(function (e) {
        return '<tr><td class="coords">' + esc(fmtDur(Math.floor(e.t))) + '<span class="sub">' + esc(e.w) + '</span></td><td><b>' + esc(e.k) + '</b><span class="sub">' + esc(e.x) + '</span></td></tr>';
      }).join('') + '</tbody></table><div class="act"><button class="btn" id="dg-hsc"><span>' + esc(t('hsClear')) + '</span></button></div>' : '<p class="na">' + esc(t('hsNone')) + '</p>'));
    box.innerHTML = '<div class="grid">' + parts + lr + mem + sys + hs + '</div>';
    var hb = $('#dg-hsc'); if (hb) hb.addEventListener('click', function () { post('/api/captive/clear', {}, null, function (x) { DG.d = x; renderDiag(); }); });
    var b = $('#dg-cmp'); if (b) b.addEventListener('click', function () { post('/api/compass/retry', {}, null, function (x) { DG.d = x; renderDiag(); }); });
  }

  var F = { d: null, up: null };
  function openFiles() {
    var m = $('#main');
    m.innerHTML = head('files', 'filesSub') + '<div id="fl"><p class="na">…</p></div>';
    loadFiles();
  }
  function loadFiles() {
    api('/api/files').then(function (d) { F.d = d; if (S.route === 'files') renderFiles(); })
      .catch(function (e) { if (e.message !== 'login' && $('#fl')) $('#fl').innerHTML = '<p class="msg">' + esc(t('fail2') + e.message) + '</p>'; });
  }
  function areaKm(b) {                                   // [w, s, e, n] -> "12 × 9 km"
    if (!b || b.length < 4) return '';
    var lat = (b[1] + b[3]) / 2 * Math.PI / 180, w = (b[2] - b[0]) * 111.32 * Math.cos(lat), h = (b[3] - b[1]) * 110.57;
    return Math.round(w) + ' × ' + Math.round(h) + ' km';
  }
  function trackDate(n) {                                // survey-20261015-123456.gpx
    var m = /survey-(\d{4})(\d\d)(\d\d)-(\d\d)(\d\d)(\d\d)/.exec(n);
    return m ? m[1] + '-' + m[2] + '-' + m[3] + ' ' + m[4] + ':' + m[5] + ' UTC' : t('noClock');
  }
  function renderFiles() {
    var d = F.d, box = $('#fl'); if (!box || !d) return;
    var h = '';
    if (!d.sd.ok) {
      h += cc('plate', '<h3>' + esc(t('sd')) + chip(false, '', t('noCard')) + '</h3><p class="na" style="margin:0">' + esc(t('noCardH')) + '</p>');
      box.innerHTML = h; return;
    }
    var free = d.sd.total - d.sd.used;
    h += '<div class="grid fgrid">' + cc('plate', '<h3>' + esc(t('sd')) + chip(true, d.sd.type, '') + '</h3>' +
      meter(t('card'), d.sd.used, d.sd.total, fmtBytes(d.sd.used) + ' / ' + fmtBytes(d.sd.total)) +
      '<div style="margin-top:12px">' + kv([[t('freeL'), fmtBytes(free)], [t('maps'), String(d.maps.length)], [t('tracks'), String(d.tracks.length)]]) + '</div>') +
      cc('plate', '<h3>' + esc(t('encT')) + chip(d.key, t('on'), t('off'), false) + '</h3><p class="fnote">' + esc(d.key ? t('encH') : t('noKeyH')) + '</p>') + '</div>';
    // maps
    var mrows = d.maps.map(function (mp) {
      var meta = [fmtBytes(mp.size)];
      if (mp.built) meta.push('OSM ' + mp.built);
      if (mp.zmin != null) meta.push('z' + mp.zmin + '–' + mp.zmax);
      if (mp.bbox) meta.push(areaKm(mp.bbox));
      if (mp.dem) meta.push(t('relief'));
      var ctl = mp.active ? '<span class="chip lit">' + esc(t('activeMap')) + '</span>'
        : mp.bad ? '<span class="chip warn">' + esc(t('badMap')) + '</span>'
        : '<button class="btn" data-use="' + esc(mp.name) + '"><span>' + esc(t('useMap')) + '</span></button>';
      ctl += '<button class="btn quiet" data-delmap="' + esc(mp.name) + '"><span>' + esc(t('del')) + '</span></button>';
      return '<div class="frow"><div class="fname"><b>' + esc(mp.name) + '</b><span>' + esc(meta.join(' · ')) + (mp.dir ? ' · ' + esc(mp.dir) : '') + '</span></div><div class="ctl">' + ctl + '</div></div>';
    }).join('');
    h += cc('sect', '<h3>' + esc(t('maps')) + '</h3>' + (mrows || '<p class="msg na">' + esc(t('noMaps')) + '</p>') +
      '<div class="frow upl"><div class="fname"><b>' + esc(t('upMap')) + '</b><span>' + esc(t('upMapH')) + '</span></div><div class="ctl">' +
      '<label class="btn"><span>' + esc(t('chooseSmap')) + '</span><input type="file" id="mapf" accept=".smap" class="sr"></label></div></div><div id="mapup"></div>');
    // tracks
    var trows = d.tracks.slice().sort(function (a, b) { return a.name < b.name ? 1 : -1; }).map(function (tr) {
      return '<div class="frow"><div class="fname"><b>' + esc(trackDate(tr.name)) + '</b><span>' + esc(tr.name) + ' · ' + fmtBytes(tr.size) + ' · ' + esc(tr.sealed ? t('sealed') : t('sealing')) + '</span></div><div class="ctl">' +
        '<button class="btn" data-gpx="' + esc(tr.name) + '"><span>' + esc(t('dlGpx')) + '</span></button><button class="btn quiet" data-deltr="' + esc(tr.name) + '"><span>' + esc(t('del')) + '</span></button></div></div>';
    }).join('');
    h += cc('sect', '<h3>' + esc(t('tracks')) + '</h3>' + (trows || '<p class="msg na">' + esc(t('noTracks')) + '</p>'));
    // chat
    var c = d.chat || {};
    h += cc('sect', '<h3>' + esc(t('chatHist')) + '</h3>' +
      '<div class="frow"><div class="fname"><b>' + esc(t('msgsN').replace('%1', c.messages || 0).replace('%2', c.convs || 0)) + '</b><span>' + esc(c.sealed ? t('chatSealed') + ' · ' + fmtBytes(c.size) : t('chatEmpty')) + '</span></div><div class="ctl">' +
      '<button class="btn" id="dlchat"' + (c.messages ? '' : ' disabled') + '><span>' + esc(t('export')) + '</span></button></div></div>' +
      (c.foreign ? '<div class="frow"><div class="fname"><b>' + esc(t('foreignT')) + '</b><span>' + esc(t('foreignH')) + '</span></div><div class="ctl"><button class="btn quiet" id="delforeign"><span>' + esc(t('del')) + '</span></button></div></div>' : ''));
    // diagnostics
    h += cc('sect', '<h3>' + esc(t('diagT')) + '</h3><div class="frow"><div class="fname"><b>' + esc(t('diagL')) + '</b><span>' + esc(t('diagH')) + '</span></div><div class="ctl">' +
      '<button class="btn" id="dldiag"><span>' + esc(t('bkBtn')) + '</span></button></div></div>');
    var sy = window.scrollY; box.innerHTML = h; window.scrollTo(0, sy);
    if (F.up) { $('#mapup').innerHTML = progBar('mapprog', t('uploading') + ' ' + F.up.name) + '<div class="ctl" style="padding:0 18px 14px"><button class="btn quiet" id="mapcancel"><span>' + esc(t('cancel')) + '</span></button></div>'; setProg('mapprog', F.up.f); bindCancel(); }
    bindFiles();
  }
  function bindCancel() { var b = $('#mapcancel'); if (b) b.addEventListener('click', function () { if (F.up && F.up.p) F.up.p.xhr.abort(); }); }
  function filesErr(e) { if (e.message !== 'login') toast(t('fail2') + e.message); }
  function bindFiles() {
    var box = $('#fl');
    box.querySelectorAll('[data-use]').forEach(function (b) {
      b.addEventListener('click', function () { b.disabled = true; api('/api/files/use', { name: b.getAttribute('data-use') }).then(function (d) { F.d = d; renderFiles(); toast(t('mapUsed')); }).catch(function (e) { b.disabled = false; filesErr(e); }); });
    });
    box.querySelectorAll('[data-delmap]').forEach(function (b) {
      twoTap(b, t('delAgain'), function () { api('/api/files/del', { kind: 'map', name: b.getAttribute('data-delmap') }).then(function (d) { F.d = d; renderFiles(); }).catch(filesErr); });
    });
    box.querySelectorAll('[data-deltr]').forEach(function (b) {
      twoTap(b, t('delAgain'), function () { api('/api/files/del', { kind: 'track', name: b.getAttribute('data-deltr') }).then(function (d) { F.d = d; renderFiles(); }).catch(filesErr); });
    });
    box.querySelectorAll('[data-gpx]').forEach(function (b) {
      b.addEventListener('click', function () { var n = b.getAttribute('data-gpx'); download('/api/dl/track?name=' + encodeURIComponent(n), n).catch(filesErr); });
    });
    var dc = $('#dlchat'); if (dc) dc.addEventListener('click', function () { download('/api/dl/chat', 'sich-chat.txt').catch(filesErr); });
    var dd = $('#dldiag'); if (dd) dd.addEventListener('click', function () { download('/api/dl/diag', 'sich-diag.json').catch(filesErr); });
    var df = $('#delforeign'); if (df) twoTap(df, t('delAgain'), function () { api('/api/files/del', { kind: 'foreign' }).then(function (d) { F.d = d; renderFiles(); }).catch(filesErr); });
    var mf = $('#mapf');
    if (mf) mf.addEventListener('change', function () {
      var f = mf.files[0]; mf.value = ''; if (!f) return;
      if (F.up) return toast(t('busyUp'));
      if (!/^[A-Za-z0-9._-]{1,42}\.smap$/i.test(f.name) || f.name[0] === '.') return toast(t('badName'));
      var free = F.d.sd.total - F.d.sd.used;
      if (f.size >= 2147483648) return toast(t('tooBig'));
      if (f.size + 1048576 > free) return toast(t('noSpace') + ' (' + fmtBytes(free) + ')');
      f.slice(0, 8).arrayBuffer().then(function (ab) {
        if (String.fromCharCode.apply(null, new Uint8Array(ab)) !== 'SICHMAP1') { toast(t('notSmap')); return; }
        F.up = { name: f.name, f: 0 };
        renderFiles();
        F.up.p = upload('/api/up?name=' + encodeURIComponent(f.name), f, function (x) { if (F.up) F.up.f = x; setProg('mapprog', x, x >= 1 ? t('finishing') : null); });
        F.up.p.then(function (r) {
          F.up = null; toast(r.warn ? r.warn : t('mapUploaded')); loadFiles();
        }).catch(function (e) { F.up = null; if (S.route === 'files') { renderFiles(); } filesErr(e); });
      });
    });
  }

  // ------------------------------------------------------------------ UPDATE
  var U = { d: null, file: null, hdr: null, busy: false, t: 0 };
  var FW_ERR = { 1: 'fwE1', 2: 'fwE2', 3: 'fwE3', 4: 'fwE4', 5: 'fwE5', 6: 'fwE6', 7: 'fwE7', 8: 'fwE8', 9: 'fwE9', 10: 'fwE10', 11: 'fwE11' };
  function openUpdate() {
    var m = $('#main');
    m.innerHTML = head('update', 'updateSub') + '<div id="upd"><p class="na">…</p></div>';
    U.file = null; U.hdr = null;
    loadFw();
  }
  function loadFw() {
    clearTimeout(U.t);
    api('/api/fw').then(function (d) {
      U.d = d; if (S.route !== 'update') return;
      renderUpdate();
      if (d.probation) U.t = setTimeout(loadFw, 2000);
    }).catch(function (e) { if (e.message !== 'login' && $('#upd')) $('#upd').innerHTML = '<p class="msg">' + esc(t('fail2') + e.message) + '</p>'; });
  }
  function revName(r) { return 'rev ' + Math.floor(r / 100) + '.' + (r % 100); }
  function cmpVer(a, b) {
    var x = String(a).split(/[.-]/), y = String(b).split(/[.-]/);
    for (var i = 0; i < 3; i++) { var p = parseInt(x[i] || 0, 10), q = parseInt(y[i] || 0, 10); if (p !== q) return p < q ? -1 : 1; }
    return 0;
  }
  function parseSfw(buf) {                               // the 192-byte header (the device checks the signature)
    var b = new Uint8Array(buf), s = function (o, n) { var r = ''; for (var i = o; i < o + n && b[i]; i++) r += String.fromCharCode(b[i]); return r; };
    if (b.length < 192 || s(0, 8) !== 'SICHFW01') return null;
    var dv = new DataView(buf);
    return { variant: s(8, 16), version: s(24, 24), built: dv.getUint32(48, true), len: dv.getUint32(52, true) };
  }
  function renderUpdate() {
    var d = U.d, box = $('#upd'); if (!box || !d) return;
    var st = S.status, h = '';
    if (d.note) h += cc('alert soft', '<b>' + esc(t('fwNote')) + '</b><span>' + esc(d.note) + '</span>');
    var state = d.probation ? '<span class="chip warn">' + esc(t('checking') + ' ' + d.probation + ' s') + '</span>' : '<span class="chip">' + esc(t('confirmed')) + '</span>';
    var prev = d.other && d.other.present ? (d.other.known ? d.other.version + (d.other.built ? ' · ' + fmtDay(d.other.built) : '') : t('unknownBuild') + ' ' + (d.other.build || '')) + (d.other.valid ? '' : ' · ' + t('broken')) : t('none2');
    h += '<div class="grid fgrid">' + cc('plate', '<h3>' + esc(t('firmware')) + state + '</h3>' + kv([
      [t('version'), '<b class="vbig">' + esc(d.fw) + '</b>', true], [t('built'), esc(fmtStamp(d.running.built))], [t('board'), (DEV === 'P4' ? 'ESP32-P4 ' + esc(revName(d.chipRev)) : 'ESP32-' + esc(DEV)) + ' · ' + esc(d.variant)],
      [t('buildId'), esc(d.running.build) + ' · ' + esc(d.running.slot)], [t('prevFw'), esc(prev)]]) +
      (d.canRollback ? '<div class="ctl" style="margin-top:14px"><button class="btn quiet" id="rollb"><span>' + esc(t('rollback') + ' ' + (d.other.version || '')) + '</span></button></div>' : '')) +
      cc('plate', '<h3>' + esc(t('webPanel')) + '</h3>' + kv([[t('version'), '<b class="vbig">' + esc(ver(st && st.node.panel)) + '</b>', true]]) +
      '<p class="fnote">' + esc(t('panelH')) + '</p><div class="ctl"><label class="btn"><span>' + esc(t('choosePkg')) + '</span><input type="file" id="pkgf" accept=".pkg" class="sr"></label></div>') + '</div>';
    // firmware upload
    var body = '';
    if (U.busy) body = progBar('fwprog', t('fwSending')) + '<p class="fnote">' + esc(t('fwDont')) + '</p>';
    else if (d.ready) body = '<p class="fnote">' + esc(t('fwReady').replace('%1', d.upVersion || '')) + '</p><div class="ctl"><button class="btn solid" id="fwrestart"><span>' + esc(t('restartNow')) + '</span></button></div>';
    else if (U.hdr) {
      var hd = U.hdr, warn = '', ok = true;
      if (hd.variant !== d.variant) { warn = t('fwOtherRev').replace('%1', hd.variant).replace('%2', d.variant); ok = false; }
      else if (hd.len + 192 !== U.file.size) { warn = t('fwE5'); ok = false; }
      else if (cmpVer(hd.version, d.fw) < 0) warn = t('fwOlder');
      else if (cmpVer(hd.version, d.fw) === 0) warn = t('fwSame');
      body = '<div class="fwcard">' + kv([[t('file'), esc(U.file.name)], [t('version'), esc(d.fw) + ' → <b>' + esc(hd.version) + '</b>'], [t('built'), esc(fmtStamp(hd.built))], [t('board'), esc(hd.variant)], [t('size'), fmtBytes(U.file.size)]]) + '</div>' +
        (warn ? '<p class="fnote warn">' + esc(warn) + '</p>' : '') +
        '<p class="fnote">' + esc(t('fwKeeps')) + '</p>' +
        '<div class="ctl"><button class="btn solid" id="fwgo"' + (ok && !(st && st.sos.active) && !d.probation ? '' : ' disabled') + '><span>' + esc(t('install')) + '</span></button><button class="btn quiet" id="fwdrop"><span>' + esc(t('cancel')) + '</span></button></div>' +
        (st && st.sos.active ? '<p class="fnote warn">' + esc(t('fwSos')) + '</p>' : '') +
        (d.probation ? '<p class="fnote warn">' + esc(t('fwWait').replace('%1', d.probation)) + '</p>' : '');
    } else body = '<p class="fnote">' + esc(t('fwH')) + '</p><div class="ctl"><label class="btn solid"><span>' + esc(t('chooseSfw')) + '</span><input type="file" id="sfwf" accept=".sfw" class="sr"></label></div>';
    h += cc('sect fwsect', '<h3>' + esc(t('fwUp')) + '</h3><div class="fwbody">' + body + '</div>');
    h += cc('sect', '<h3>' + esc(t('safetyT')) + '</h3><ul class="steps"><li>' + esc(t('safe1')) + '</li><li>' + esc(t('safe2')) + '</li><li>' + esc(t('safe3')) + '</li><li>' + esc(t(DEV === 'P4' ? 'safe4' : 'safe4one')) + '</li></ul>');
    var sy = window.scrollY; box.innerHTML = h; window.scrollTo(0, sy);
    bindUpdate();
  }
  function waitBack(msgEl) {                             // after the restart: wait for the device, then the login
    var t0 = Date.now();
    (function poll() {
      if (Date.now() - t0 > 120000) { if (msgEl) msgEl.textContent = t('noBack'); return; }
      fetch('/api/auth', { cache: 'no-store' }).then(function (r) { if (r.ok) location.reload(); else setTimeout(poll, 2500); }).catch(function () { setTimeout(poll, 2500); });
    })();
  }
  function restartForFw() {
    var box = $('.fwbody');
    if (box) box.innerHTML = '<p class="fnote"><b>' + esc(t('restarting')) + '</b> ' + esc(t('fwBack')) + '</p><p class="fnote" id="fwwait"></p>';
    S.inApp = false;                                     // no reconnect / login screen while it is down
    if (S.ws) { try { S.ws.onclose = null; S.ws.close(); } catch (e) { } S.ws = null; }
    var tries = 0;
    (function go() {
      api('/api/reboot', {}).catch(function (e) { if (e.status === 409 && ++tries < 5) return setTimeout(go, 700); });
    })();
    setTimeout(function () { waitBack($('#fwwait')); }, 8000);
  }
  function bindUpdate() {
    var sf = $('#sfwf');
    if (sf) sf.addEventListener('change', function () {
      var f = sf.files[0]; sf.value = ''; if (!f) return;
      f.slice(0, 192).arrayBuffer().then(function (ab) {
        var hd = parseSfw(ab);
        if (!hd) { toast(t('fwE1')); return; }
        U.file = f; U.hdr = hd; renderUpdate();
      });
    });
    var drop = $('#fwdrop'); if (drop) drop.addEventListener('click', function () { U.file = null; U.hdr = null; renderUpdate(); });
    var go = $('#fwgo');
    if (go) go.addEventListener('click', function () {
      if (U.busy) return;
      U.busy = true; renderUpdate();
      upload('/api/fw', U.file, function (x) { setProg('fwprog', x, x >= 1 ? t('fwVerify') : null); }).then(function () {
        U.busy = false; U.file = null; U.hdr = null;
        toast(t('fwOk'));
        restartForFw();
      }).catch(function (e) {
        U.busy = false;
        var code = e.data && e.data.code, msg = code && FW_ERR[code] ? t(FW_ERR[code]) : e.message;
        if (e.message !== 'login') { toast(t('fail2') + msg); U.file = null; U.hdr = null; loadFw(); }
      });
    });
    var rs = $('#fwrestart'); if (rs) rs.addEventListener('click', restartForFw);
    var rb = $('#rollb');
    if (rb) twoTap(rb, t('rollAgain'), function () {
      api('/api/fw/rollback', {}).then(function () {
        var box = $('.fwbody'); if (box) box.innerHTML = '<p class="fnote"><b>' + esc(t('restarting')) + '</b> ' + esc(t('rollBack')) + '</p><p class="fnote" id="fwwait"></p>';
        S.inApp = false; if (S.ws) { try { S.ws.onclose = null; S.ws.close(); } catch (e) { } S.ws = null; }
        setTimeout(function () { waitBack($('#fwwait')); }, 8000);
      }).catch(function (e) { if (e.message !== 'login') toast(t('fail2') + e.message); });
    });
    var pf = $('#pkgf');
    if (pf) pf.addEventListener('change', function () {
      var f = pf.files[0]; pf.value = ''; if (!f) return;
      f.arrayBuffer().then(function (ab) {
        return fetch('/api/webpkg', { method: 'POST', headers: { 'X-SICH': '1', 'Content-Type': 'application/octet-stream' }, credentials: 'same-origin', body: ab });
      }).then(function (r) { return r.json().catch(function () { return {}; }).then(function (j) { if (r.status === 401) { showLogin(t('loggedOut')); throw new Error('login'); } if (!r.ok || !j.ok) throw new Error(j.msg || j.error || ('HTTP ' + r.status)); return j; }); })
        .then(function (j) { toast(t('pkgOk').replace('%1', ver(j.panel))); setTimeout(function () { location.reload(); }, 1800); })
        .catch(function (e) { if (e.message !== 'login') toast(t('fail2') + e.message); });
    });
  }
  var toastT = 0;
  function toast(msg) {
    var el = $('#toast');
    if (!el) { el = document.createElement('div'); el.id = 'toast'; el.className = 'toast'; el.setAttribute('role', 'status'); document.body.appendChild(el); }
    el.innerHTML = cc('', esc(msg)); el.style.display = '';
    clearTimeout(toastT); toastT = setTimeout(function () { el.style.display = 'none'; }, 3500);
  }
  // ------------------------------------------------------------------ start
  document.addEventListener('visibilitychange', function () { if (document.visibilityState === 'visible' && S.inApp && !S.ws) connectWs(); });
  if (lang) setLang(lang);
  api('/api/auth').then(function (a) { if (a.in) startApp(); else showLogin(); }).catch(function () { showLogin(t('noLink')); });
})();
