"""Index the Windows commands and the Mac equivalents in all three launchers.

Declaration sites include custom painted controls and their event handlers.
Only separately recorded detached actions are counted as runtime checks.
"""
import argparse
import csv
import re
from pathlib import Path
from collections import Counter

root = Path(__file__).resolve().parents[2]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--out', type=Path, default=root/'build-mac-logs')
parser.add_argument('--widgets', type=Path, help='Successful run_controls.py widgets log')
args = parser.parse_args()
out = args.out
out.mkdir(parents=True, exist_ok=True)
widgets = {}
if args.widgets:
    log = args.widgets.read_text()
    if not re.search(r'^TOTAL \d+ detached controls \d+ actions \d+ picker bindings 0 failures$', log, re.M):
        parser.error('The supplied widgets log is incomplete or failed.')
    for action, group, key in re.findall(r'^(PRESS|BIND) widget-(\d+)-(\S+) ', log, re.M):
        widgets[group, key] = 'Detached Swift picker binding' if action == 'BIND' else 'Detached AppKit target/action'
windows = (root/'port/app/launcher_hub.inl').read_text()
native = (root/'port/mac/launcher/SettingsWindow.swift').read_text()
swift = {}
for g, section, label, key, low, choices in re.findall(
        r'SettingRow\(group: (\d+), section: "(.*?)", label: "(.*?)", key: "(.*?)", initial: (.*?), choices: (.*?)\)', native):
    swift[g,key] = (label, tuple(map(int,re.findall(r'-?\d+',low))), section, re.findall(r'"([^"]*)"', choices))
results = Counter()
with (out/'settings.csv').open('w') as f:
    w = csv.writer(f)
    w.writerow(['Group','Windows label','Key','Windows default/min/max/step','Swift label','Swift default/min/max/step','Static check',
                'Shared Swift control in Mac, Brawl and Qt','Detached evidence','Windows section','Swift section',
                'Windows choices','Swift choices','Behavior note'])
    for group,section,label,key,rest in re.findall(r'\{(\d+),L"([^"]*)",L"([^"]*)","([^"]*)"([^}]*)\}',windows):
        vals = list(map(int,re.findall(r'-?\d+',rest.split('L"')[0])))
        limits = tuple(vals + [0,0,1,1][len(vals):])
        choices = re.findall(r'L"([^"]*)"', rest)
        choices = choices[0].split('|') if choices else []
        name,slimits,ssection,schoices = swift.get((group,key),('',(),'',[]))
        match = (label,limits,section,choices) == (name,slimits,ssection,schoices)
        state = 'missing' if not name else 'filtered' if key in ('!left','!pointer') else 'match' if match else 'different'
        note = {'lcancel_flash_mode':'Windows quick controls skip TE modes. Native picker lists all choices.',
                '!edition':'Mac labels a custom color separately.'}.get(key,'')
        results[state] += 1
        w.writerow([group,label,key,limits,name,slimits,state,
                    'Windows pointer only' if state == 'filtered' else 'SettingsWindow.swift',
                    widgets.get((group,key),''),section,ssection,' | '.join(choices),' | '.join(schoices),note])
print('Settings rows',dict(results))
if args.widgets and set(widgets) != {k for k in swift if k[1] not in ('!left','!pointer')}:
    parser.error('The detached widgets do not match the current settings table.')

def styles(path, scope):
    if path.suffix != '.swift':
        return ['Qt' if '/qt/' in str(path) else 'Windows']
    if path.name == 'BrawlNative.swift':
        return ['Brawl']
    if scope in ('ContentView', 'Sidebar', 'AccountCard', 'PlayPage', 'ClassicPlayPage'):
        return ['Mac']
    if path.name == 'Embed.swift':
        return ['Qt']
    if (path.name in ('SettingsWindow.swift', 'LobbyPage.swift') or
            path.name == 'ChatViews.swift' and scope not in ('ChatWindowView', 'DockedChats') or
            scope in ('PlayerRow', 'PlayerMenu', 'InviteBanner', 'PartyInvitation', 'RoomButton')):
        return ['Mac', 'Brawl', 'Qt']
    return ['Mac', 'Brawl']

scans = [
    (['port/app/launcher*.cpp','port/app/launcher*.inl'],
     r'\b(?:make|AppendMenuW?|CreateWindow(?:Ex)?W?|InsertMenuW?|button|checkbox|toggle|menu_item|hit|hits\.push_back|tracks\.push_back|frame_button|outline_button|picker_button|place_edit|radio|set_button)\s*\('),
    (['port/linux/launcher/qt/**/*.cpp'],
     r'\b(?:Q\w*Button|QAction|QMenu|QCheckBox|QComboBox|QLineEdit|QSpinBox|QSlider|QShortcut|QPlainTextEdit|addAction|addMenu|button|hit|frame_button|outline_button)\b'),
    (['port/mac/launcher/*.swift'],
     r'\b(?:Button|Toggle|Menu|Picker|Slider|TextField|SecureField|Stepper|SettingRow|SettingsLink|Link|TextEditor|ColorPicker|DatePicker|CommandGroup|CommandMenu|NSMenuItem|onDrop|contextMenu|searchable|onSubmit|onKeyPress|keyboardShortcut|onTapGesture|gesture|ToolbarItem|NSColorPanel|NSOpenPanel|NSSavePanel|addButton|tool)\b')]
source = {style: [] for style in ('Windows','Qt','Mac','Brawl')}
totals = Counter()
commands = {}
with (out/'controls.csv').open('w') as f:
    w = csv.writer(f)
    w.writerow(['Style','Source','Line','Declaration','Runtime check','Scope'])
    for patterns,expr in scans:
        for pat in patterns:
            for p in sorted(root.glob(pat)):
                scope = p.stem
                for i,line in enumerate(p.read_text(errors='replace').splitlines(),1):
                    code = re.split(r'(?<!:)//', line, maxsplit=1)[0].strip()
                    if not code: continue
                    owner = re.match(r'^(?:@MainActor )?(?:final )?(?:struct|class|enum)\s+(\w+)',code)
                    if owner and p.suffix == '.swift': scope = owner.group(1)
                    key = re.search(r'SettingRow\(group: (\d+),.*?key: "([^"]*)"', code)
                    if key and key[2] in ('!left', '!pointer'): continue
                    for style in styles(p,scope):
                        ref = f'{p.relative_to(root)}:{i}'
                        source[style].append((ref,code))
                        if style == 'Windows':
                            for name in re.findall(r'\b(?:ID|A)_[A-Z0-9_]*[A-Z0-9]\b',code):
                                if name not in commands or re.search(r'\bcase '+name+r'\s*:',code):
                                    commands[name] = ref
                        if re.search(expr,code):
                            evidence = widgets.get(key.groups(),'') if key else ''
                            w.writerow([style,str(p.relative_to(root)),i,code,evidence or 'source only',scope])
                            totals[style] += 1
print('Declaration and event sites by style',dict(totals))
print('Windows named commands',len(commands))

# Each named Windows action has a source anchor or a documented difference.
# The page-level rows in controls.csv cover controls without a named ID.
mapping = {}
def equivalent(ids, native, qt, note='', brawl=None):
    for cmd in ids.split():
        if cmd in mapping: raise ValueError('Duplicate command '+cmd)
        mapping[cmd] = (native, brawl or native, qt, note)

equivalent('A_NAV','struct Sidebar','A_NAV',brawl='struct BrawlSidebar')
equivalent('A_TOOL','struct LauncherCommands','A_TOOL')
equivalent('A_ME','struct AccountCard','A_ME',brawl='struct BrawlSidebar')
equivalent('A_STATUS','struct StatusBar','A_STATUS')
equivalent('A_BETA ID_BETA_SWITCH','"lobby_beta"','A_BETA')
equivalent('A_SB_DOWNLOADS ID_SB_DOWNLOADS','"sb_downloads"','A_SB_DOWNLOADS')
equivalent('A_BUILD_MENU ID_VERSIONS','struct BuildPage','G_CHOOSE_VERSION')
equivalent('ID_UPDATE','"update_press"','G_UPDATE')
equivalent('ID_THEME','LauncherColor','look_menu')
equivalent('ID_LANGUAGE','"language"','add_languages')
equivalent('ID_BROWSE ID_ISO_EDIT','"choose_disc"','G_BROWSE','Disc picker and drag-and-drop')
equivalent('A_PLAY_OFFLINE ID_PLAY','playMelee(','G_PLAY')
equivalent('ID_SLIPPI_GET','"Get Slippi Launcher"','G_GET_SLIPPI')
equivalent('A_RAIL_ART','struct RailPicture','rail_picture_menu')
equivalent('ID_BUILD ID_LOG ID_WARM_CACHE','','','Windows legacy build tools only')
equivalent('ID_WII_SETUP','','','Windows Wii setup companion only')
equivalent('ID_TIMER ID_TIMER_STANDBY','','','Internal timer')
equivalent('A_PLAY_LISTED','','','Mac deliberately disallows downgrade to a listed older copy')
equivalent('A_SIGN_IN','"yg_connect"','A_SIGN_IN')
equivalent('A_PLAY A_QUEUE','"queue"','A_QUEUE')
equivalent('A_MY_MAIN','"mains"','A_MY_MAIN')
equivalent('A_ELO','"elo"','A_ELO')
equivalent('A_RAIL_TAB A_TAB_ONLINE A_TAB_FRIENDS','struct PlayersPane','A_RAIL_TAB')
equivalent('A_TAB_ROOMS','struct RoomsTable','A_NAV')
equivalent('A_TAB_LIVE','struct SpectatePage','A_NAV')
equivalent('A_FILTER','static let filters =','live_category_->addItem','Five match types and player name or code search')
equivalent('A_LIVE_ROW A_LIVE_WATCH A_WATCH','struct SpectatePage','A_WATCH_LIVE')
equivalent('A_PLAYER_WATCH A_WATCH_PLAYER','"watch"','A_WATCH_PLAYER')
equivalent('A_ADD_TYPED','"friend"','A_ADD_TYPED')
equivalent('A_PLAYER_MENU A_PMENU_ITEM','struct PlayerMenu','A_PLAYER')
equivalent('A_HUB','struct SettingsWindow','mac_settings')
equivalent('A_CREATE A_CR_STEP A_PUBLIC A_PRIVATE A_CR_CANCEL A_CR_GO','struct CreateRoomSheet','dialogs::create_room')
equivalent('A_CODE_JOIN A_JOIN_CODE','"join_text"','A_JOIN_CODE')
equivalent('A_ROOM','"room_join"','A_ROOM')
equivalent('A_ROOM_COPY A_GAME_ROOM_COPY A_COPY_ROOM','CopyRoomButton','room_share_code')
equivalent('A_PARTY_INVITE A_ROOM_INVITE','"party_invite"','A_PARTY_INVITE')
equivalent('A_PARTY_START A_ROOM_START','"party_start"','A_PARTY_START')
equivalent('A_ROOM_LEAVE A_LEAVE_ROOM','"party_leave"','A_LEAVE_ROOM')
equivalent('A_JOIN_PARTY','"party_join"','party_join')
equivalent('A_INV_ACCEPT','respond(invite, accepting: true)','respond(invite, accepting: true)','Qt embeds the shared banner above public chat.')
equivalent('A_INV_DECLINE','respond(invite, accepting: false)','respond(invite, accepting: false)')
equivalent('A_CHAT_TIMES','"chattimes"','"chattimes"')
equivalent('A_DM_STYLE','"dmstyle"','"dmstyle"')
equivalent('A_CHAT_PARTY','"party_chat"','"party_chat"')
equivalent('A_CHAT_NEWEST','"Newest"','"Newest"')
equivalent('A_CHAT_DELETE','"chat_delete"','"chat_delete"')
equivalent('A_DM_ADD','"friend"','friend_action','From the corresponding player menu')
equivalent('A_DM_TAB A_DM_FOCUS','struct ChannelTab','struct ChannelTab')
equivalent('A_DM_CLOSE','"dm_close"','"dm_close"')
equivalent('A_DM_DRAG','struct DockedWindow','struct DockedWindow')
equivalent('A_DM_JOIN','"party_code"','"party_code"')
equivalent('A_DM_PICK A_DM_PICK_ITEM','orderFrontCharacterPalette','orderFrontCharacterPalette','System picker plus typed game emotes')
equivalent('A_DM_SEND','"dm_send"','"dm_send"')
equivalent('A_MENTION','mentionSuggestions','mentionSuggestions')
equivalent('A_MSG_CANCEL','struct Composer','struct Composer')
equivalent('A_MSG_MORE A_MSG_REPLY','struct LineMenu','struct LineMenu')
equivalent('A_MSG_TRANSLATE','translation.select(line','translation.select(line','User-invoked macOS translation on one public message, excluding invites.')
equivalent('A_REACT_ADD A_REACT_CHIP A_REACT_LINE A_REACT_QUICK','"chat_react"','"chat_react"')
equivalent('A_SPLIT','VSplitView','set_ini_value("roomsplit"','The native styles divide vertically. Qt divides horizontally.')
equivalent('A_CHAT_RAIL_KEEP A_CR_KEEP A_DM_PICK_KEEP A_PMENU_CLOSE A_PMENU_KEEP','','','Windows overlay event handling')
equivalent('ID_CANCEL ID_NOTE ID_SEND ID_SEND_LOGS','struct ReportPage','dialogs::send_logs')
equivalent('ID_MODS','struct ModsPage','ModsPage::shown')
equivalent('ID_MOD_FOLDER','openModsFolder','mods_dir')
equivalent('ID_MOD_LINK','"mod_link"','link_file')
equivalent('ID_MOD_RESCAN','"mod_rescan"','mods::rescan')
equivalent('ID_MOD_BUTTON ID_MOD_REMOVE ID_MOD_SKINS ID_MOD_TOGGLE ID_MOD_UPDATE','"mod_press"','mods::press')
equivalent('ID_REPLAY_HISTORY','"Match history"','struct LobbyPage','Qt opens via Settings')
equivalent('ID_REPLAY_ASPLAYED','"replay_as_played"','R_AS_PLAYED')
equivalent('ID_REPLAY_BROWSE','"replay_browse"','R_BROWSE')
equivalent('ID_REPLAY_FOLDER','"replay_folder"','R_FOLDER')
equivalent('ID_REPLAY_HIDESHORT','"replay_hide_short"','R_HIDE_SHORT')
equivalent('ID_REPLAY_LIST','struct ReplaysPage','ReplaysPage::')
equivalent('ID_REPLAY_LIVE','"replay_live"','R_LIVE')
for control in ('BACK','NEXT','PREV'):
    equivalent('ID_REPLAY_'+control,'struct ReplaysPage','R_'+control,'Native navigation uses the list and sheets')
equivalent('ID_REPLAY_QUEUE','"replay_queue"','R_WATCH_QUEUE')
equivalent('ID_REPLAY_QUEUE_CLEAR','"replay_queue_clear"','R_CLEAR_QUEUE')
equivalent('ID_REPLAY_REFRESH','"replays_refresh"','R_REFRESH')
equivalent('ID_REPLAY_SAVE','"save_replays"','R_SAVE')
equivalent('ID_REPLAY_SEARCH','replayFilter','search_')
equivalent('ID_REPLAY_SORT','"replay_sort"','R_SORT')
equivalent('ID_REPLAY_WATCH','"replay_watch"','R_WATCH')

unresolved = []
with (out/'control-map.csv').open('w') as f:
    w = csv.writer(f)
    w.writerow(['Windows command','Windows','Mac','Brawl','Qt','Difference or note'])
    for command,ref in sorted(commands.items()):
        if command not in mapping:
            unresolved.append(command)
        native,brawl,qt,note = mapping.get(command, ('','','','Requires review'))
        cells = []
        for style,anchor in zip(('Mac','Brawl','Qt'), (native,brawl,qt)):
            if not anchor:
                cells.append('')
                continue
            match = next((ref for ref,code in source[style] if anchor in code),None)
            if not match: unresolved.append(f'{command} {style} {anchor}')
            cells.append((match or 'No source match')+' '+anchor)
        w.writerow([command,ref,*cells,note])
if unresolved:
    print('Missing source references',unresolved)
    raise SystemExit(1)
if results['missing'] or results['different'] or not results['match']:
    raise SystemExit('Settings differ from the Windows table. Review settings.csv.')
