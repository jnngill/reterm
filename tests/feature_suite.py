"""Tests the menus that came after the first version: phonebook tools, costs, swapping,
drivers, protocols, faxes and the rest. Works like config_suite.py."""
import os
import sys
import time

import config_suite as cs
import g3
from config_suite import BOOK, N, modem, ok

N.update({'altf11': 0x8B00, 'altf12': 0x8C00})


def open_port(b):
    """The port opens at the start when the settings have been saved."""
    if not b.get('RETERM.CFG'):
        b.put('RETERM.CFG', 'PORT=1\n')
    return ''


def commafile_goes_in_and_out(b):
    b.put('IN.CSV', 'Name,Number,Baud,User,Password,Comment1,Comment2\n"Big, ""the"" BBS",555-1,9600,joe,pw,one,two\nPlain,42\n')
    b.run(['<altd>', 'i' + '<down>' * 3 + '<enter>', '<bs>' * 9 + 'IN.CSV<enter>', 'i' + '<down>' * 4 + '<enter>', '<bs>' * 9 + 'OUT.CSV<enter>', '<esc>'])
    book = b.get('RETERM.FON')
    ok('Big, "the" BBS|555-1|1|9600|8N1|ANSI|joe|pw|' in book and '|one|two|' in book, book)
    ok('Plain|42|1|19200|' in book, book)
    ok('"Big, ""the"" BBS","555-1","9600","joe","pw","one","two"' in b.get('OUT.CSV'), b.get('OUT.CSV'))


def bbs_list_is_imported_by_columns(b):
    rows = ['NAME                     NUMBER       BAUD', '-' * 44, 'First Board              45-12345678  14400', 'Second Board             45-87654321  2400']
    b.put('BBSLIST.TXT', '\n'.join(rows) + '\n')
    b.run(['<altd>', 'i<enter>', '<enter>', '<esc>'])
    book = b.get('RETERM.FON')
    ok('First Board|45-12345678|1|19200|' in book and 'Second Board|45-87654321|1|2400|' in book, book)
    ok('NAME' not in book, book)


def nodes_are_found_in_a_nodelist(b):
    b.put('NODELIST.001', ';A test\nZone,2,Europe,Here,Ann_Lee,45-1,9600,CM\nHost,230,Danish_Net,Aarhus,Bo_Berg,45-2,9600,CM\n,7,Quiet_Place,Odense,Eva_Holm,45-7777,33600,CM\n,8,Other_Place,Odense,Ib_Dam,45-8888,2400,CM\n')
    b.run(['<altd>', 'i<down><down><enter>', '<enter>', 'eva holm<enter>', '<esc>'])
    book = b.get('RETERM.FON')
    ok('Quiet Place|45-7777|1|19200|' in book and 'Eva Holm|2:230/7 Odense' in book, book)
    ok('Other' not in book, book)


def global_edit_changes_the_range(b):
    b.put('RETERM.FON', BOOK)
    b.run(['<altd>', 'g<enter>', '<bs><bs><bs>2-2<enter>', '<down><down><down><enter>', '<bs>' * 6 + '2400<enter>', '<esc><esc>'])
    r = b.get('RETERM.FON').splitlines()
    ok('|19200|' in r[0] and '|2400|' in r[1], r)


def sorting_goes_the_other_way(b):
    b.put('RETERM.FON', BOOK)
    b.run(['<altd>', 's<down><enter>', 'v', '<esc>'])
    r = b.get('RETERM.FON').splitlines()
    ok(r[0].startswith('BETA') and r[1].startswith('ALPHA'), r)


def quickdial_tags_and_dials(b):
    b.put('RETERM.FON', BOOK)
    b.run(['<altd>', '2<enter>', '', '<esc>'], peer=modem({b'222': b'\r\nCONNECT 9600\r\n'}))
    ok(b'ATDT222\r' in b.got and b'ATDT111' not in b.got, b.got)


def the_form_keeps_the_new_fields(b):
    b.put('RETERM.FON', BOOK)
    b.run(['<altd>', 'e' + '<down>' * 10 + 'hello<down>there<down><down>08:00-23:00<down><down><down><bs>14', '<f10>', '<esc>'])
    r = b.get('RETERM.FON').splitlines()
    ok(r[0].endswith('|0,0,0,0,14|hello|there||08:00-23:00||'), r[0])


def phonebook_password_is_asked(b):
    b.put('RETERM.FON', BOOK)
    b.run(['<altd>', 'o<down><enter>', 'tiger<enter>', 'tiger<enter>', '<esc>', '<esc>'])
    ok('%PASSWORD ' in b.get('RETERM.FON') and 'tiger' not in b.get('RETERM.FON'), b.get('RETERM.FON'))
    s = b.run(['<altd>', 'wrong<enter>', '<altd>', 'tiger<enter>'])
    ok('ALPHA' not in s[1] and 'ALPHA' not in s[2], s[2])
    ok('ALPHA' in s[4], s[4])


def call_costs_follow_the_keywords(b):
    b.put('RETERM.CFG', 'COSTKEY2=50\n')
    b.put('TERMINAT.CST', '@START 100\n@CHARGESECOND 60\n@DISCOUNT 10\nALL xxxxxxx 00:00-24:00 300\n')
    b.put('RETERM.FON', BOOK)
    b.run(['<altd><enter>', '', '', '<alth>', ''], peer=modem({b'111': b'\r\nCONNECT 9600\r\n'}))
    # 1.00 to start, 0.50 for connecting, one full minute at 3.00, less 10 percent
    ok('4.05' in b.get('USAGE.LOG'), b.get('USAGE.LOG'))
    ok('405 0' in b.get('RETERM.MON').replace('\r', ' ') and 'DAY 20' in b.get('RETERM.MON'), b.get('RETERM.MON'))
    ok('|1,' in b.get('RETERM.FON') and ',405|' in b.get('RETERM.FON'), b.get('RETERM.FON'))


def second_cost_table_is_used(b):
    b.put('RETERM.CFG', 'COST_FILE2=OTHER.CST\n')
    b.put('TERMINAT.CST', '999 xxxxxxx 00:00-24:00 1\n')
    b.put('OTHER.CST', '@PAYBYPERIOD 7\nALL xxxxxxx 00:00-24:00 600\n')
    b.put('RETERM.FON', BOOK)
    b.run(['<altd><enter>', '', '<alth>', ''], peer=modem({b'111': b'\r\nCONNECT 9600\r\n'}))
    ok('sec, 0.07' in b.get('USAGE.LOG'), b.get('USAGE.LOG'))


def cost_editor_saves_a_line(b):
    b.put('TERMINAT.CST', '% mine\nALL xxxxxxx 00:00-24:00 300\n')
    b.run(['<alto>', '<up>' * 3 + '<enter>', '<down>' * 6 + '<enter>', '<down>7', 's', '<esc><esc><esc>'])
    ok('ALL xxxxxx- 00:00-24:00 300' in b.get('TERMINAT.CST') and '% mine' in b.get('TERMINAT.CST'), b.get('TERMINAT.CST'))


def country_code_is_left_out(b):
    b.put('RETERM.CFG', 'COUNTRY=45\nINTL=011\n')
    b.put('RETERM.FON', 'HOME|45-123|1|19200|8N1|ANSI||||\nAWAY|+44-77|1|19200|8N1|ANSI||||\n')
    b.run(['<altd><enter>', '', '<space>', '', '<esc>'], peer=modem({b'123': b'\r\nBUSY\r\n'}))
    ok(b'ATDT123\r' in b.got, b.got)
    b.got = b''
    b.run(['<altd><down><enter>', '', '<esc>'], peer=modem({b'99': b''}))
    ok(b'ATDT01144-77\r' in b.got, b.got)


def mini_script_logs_in(b):
    b.put('RETERM.CFG', 'SCRIPT_DELAY=10\n')
    b.put('RETERM.FON', 'ALPHA|111|1|19200|8N1|ANSI|Joe Doe|secret|7|\n')
    seen = []

    def peer(new):
        if b'ATDT111\r' in new and not seen:
            seen.append(1)
            return b'\r\nCONNECT 9600\r\n\r\nWhat is your FIRST NAME? '
        if b'Joe\r' in b.got and len(seen) == 1:
            seen.append(1)
            return b'\r\nWhat is your LAST name? '
        if b'Doe\r' in b.got and len(seen) == 2:
            seen.append(1)
            return b'\r\nPassword: '
        return None
    b.run(['<altd><enter>'] + [''] * 10, peer=peer)
    ok(b.got.index(b'Joe\r') < b.got.index(b'Doe\r') < b.got.index(b'secret\r'), b.got)


def config_password_stops_the_menu(b):
    b.put('RETERM.CFG', 'LOCK1=OPEN\n')
    s = b.run(['<alto>', 'no<enter>', '<alto>', 'open<enter>'])
    ok('Configuration password' in s[1] and 'Change configuration' not in s[2], s[1], s[2])
    ok('Change configuration' in s[4], s[4])


def program_password_is_asked(b):
    b.put('RETERM.CFG', 'PRG_PW=SESAME\nOPEN_SCR=0\n')
    s = b.run(['sesame<enter>', '<alto>'])
    ok('Password' in s[0], s[0])
    ok('Change configuration' in s[2], s[2])


def scrambled_files_load_again(b):
    b.put('RETERM.CFG', 'CRYPT=1\nCRYPT_LOG=1\n')
    b.put('RETERM.FON', BOOK)
    b.run(['<altd>', 'v', '<esc>', '<alt7>'])
    ok('ALPHA' not in b.get('RETERM.FON') and 'secret' not in b.get('RETERM.FON'), b.get('RETERM.FON'))
    ok('CRYPT' not in b.get('RETERM.CFG'), b.get('RETERM.CFG'))
    s = b.run(['<altd>'])
    ok('ALPHA' in s[1] and 'BETA' in s[1], s[1])


def taller_screens_work(b):
    s = b.run(['<altm><up><up><up><up><up><enter>', '<alto>', '<esc>', '<altm><up><up><enter>', '<alto>', '<esc>'])
    ok('Change configuration' in s[2] and 'Change configuration' in s[5], s[2], s[5])
    ok('Alt-Z Help' in s[4].split('\n')[24], s[4])


def screen_options_draw(b):
    b.put('RETERM.CFG', 'INDIRECT=1\nPALETTE=3\nFADE=1\nINTENSITY=1\nWIN_SOUND=1\nEXPLODE=1\nBLIND=1\nSNAKES=1\n')
    s = b.run(['<alto>', '<esc>', '<altm><down><down><down><down><down><down><enter>', '', '<esc>'])
    ok('Change configuration' in s[1], s[1])
    ok('Alt-Z Help' not in s[4] and '■■' in s[4].replace(' ', '') , s[4])
    ok('Alt-Z Help' in s[5], s[5])


def low_ascii_has_no_line_drawing(b):
    b.put('RETERM.CFG', 'LOW_ASCII=1\n')
    s = b.run(['<alto>'])
    ok('Change configuration' in s[1] and not any(ord(c) > 127 for c in s[1]), s[1])


def every_config_page_opens(b, first, last):
    for page in range(first, last):
        s = b.run(['<alto>' + '<down>' * page + '<enter>'] + ['<esc><esc>'])
        ok('Alt-Z Help' in s[2], page, s[1])


def config_pages_a(b): every_config_page_opens(b, 0, 5)
def config_pages_b(b): every_config_page_opens(b, 5, 10)
def config_pages_c(b): every_config_page_opens(b, 10, 15)


def swapping(b, method):
    b.put('SNAP.END', '')
    b.put('RETERM.CFG', 'SWAP_METHOD=%d\nSWAP_SHELL=1\nKEYRUN2=RUN.BAT !P\n' % method)
    b.put('RUN.BAT', 'echo port %1 > RAN.TXT\ndir RETERM.SWP > SWP.TXT\nmem > MEM.TXT\n')
    s = b.run(['<hold_ctrlshift><ctrlf2>', '<hold_none>', '', '<altd>', '<esc>', '<alto>'])
    ok('port 1' in b.get('RAN.TXT'), b.get('RAN.TXT'), s[3])
    ok('Private phonebook' in s[4], s[4])
    ok('Change configuration' in s[6], s[6])
    return b


def swap_to_disk_runs_and_returns(b):
    swapping(b, 3)
    ok('RETERM' in b.get('SWP.TXT') and 'SWP' in b.get('SWP.TXT'), 'no swap file while the program ran', b.get('SWP.TXT'))
    ok(not os.path.exists(b.dir + '/RETERM.SWP'), 'the swap file was left behind')


def no_swapping_runs_and_returns(b):
    swapping(b, 0)
    ok('not found' in b.get('SWP.TXT').lower() or 'SWP ' not in b.get('SWP.TXT'), b.get('SWP.TXT'))


def swapping_keeps_the_line(b):
    b.put('SNAP.END', '')
    b.put('RETERM.CFG', 'SWAP_METHOD=3\nSWAP_SHELL=1\nKEYRUN2=RUN.BAT\n')
    b.put('RUN.BAT', 'echo ran > RAN.TXT\n')

    def peer(new):
        return b'after the swap\r\n' if b'ping' in new else None
    s = b.run([open_port(b), '<hold_ctrlshift><ctrlf2>', '<hold_none>', '', 'ping', ''], peer=peer)
    ok('ran' in b.get('RAN.TXT') and b'ping' in b.got, b.got)
    ok('after the swap' in s[6], s[6])


def bios_driver_talks(b):
    b.put('RETERM.CFG', 'DRIVER=2\nBAUD=9600\n')
    s = b.run([open_port(b), 'ping', '', ''], peer=lambda new: b'pong 123\r\n' if b'ping' in new else None)
    ok('pong 123' in s[4], s[4], b.got)


def fossil_driver_talks(b):
    import shutil
    shutil.copy(cs.ROOT + '/build/FOSSIL.EXE', b.dir)
    b.put('RETERM.CFG', 'DRIVER=1\n')
    s = b.run([open_port(b), 'ping', '', '<altm>' + '<up>' * 8 + '<enter>'],
              peer=lambda new: b'pong 123\r\n' if b'ping' in new else None, before='FOSSIL')
    ok('pong 123' in s[3], s[3], b.got)
    ok('Test FOSSIL' in s[4], s[4])


def fossil_missing_is_said(b):
    b.put('RETERM.CFG', 'DRIVER=1\n')
    s = b.run([open_port(b), '<altn>'])
    ok('No FOSSIL driver' in s[1] + s[2], s[1], s[2])


def irq_is_found(b):
    s = b.run([open_port(b) + '<alto>c' + '<up>' * 3, '<enter>'], peer=lambda new: None)
    ok('interrupt 4' in s[2], s[2])


def modem_is_found(b):
    s = b.run([open_port(b) + '<alto>c<up>', '<enter>', '', '', ''], peer=lambda new: b'\r\nOK\r\n' if b'AT\r' in new else None)
    ok(any('A modem answers on COM1' in x for x in s), s[2], s[5], b.got)


def external_protocol_runs(b):
    b.put('SNAP.END', '')
    b.put('RETERM.PRO', 'PROTO 3\nNAME Fake\nFILE FAKE.BAT\nUPLOAD !P !B !F !@\nDOWNLOAD get !P\nKEY F\nBATCH 1\n')
    b.put('FAKE.BAT', 'echo %1 %2 %3 %4 >> RAN.TXT\nif exist RETERM.LST type RETERM.LST >> RAN.TXT\n')
    s = b.run([open_port(b), '<pgdn>', 'f', '', '<altd>'], peer=lambda new: None)
    ok('F Fake' in s[2], s[2])
    ok('get 1' in b.get('RAN.TXT'), b.get('RAN.TXT'), s[3])
    ok('Private phonebook' in s[5], s[5])


def signature_starts_a_download(b):
    b.put('SNAP.END', '')
    b.put('RETERM.PRO', 'PROTO 1\nNAME Fake\nFILE FAKE.BAT\nDOWNLOAD auto\nSIGNATURE FAKE!\nAUTODOWNLOAD 1\n')
    b.put('FAKE.BAT', 'echo %1 >> RAN.TXT\n')
    b.run([open_port(b), 'go', '', ''], peer=lambda new: b'here comes FAKE!' if b'go' in new else None)
    ok('auto' in b.get('RAN.TXT'), b.get('RAN.TXT'))


def simulation_shows_codes(b):
    s = b.run(['<altm>' + '<down>' * 9 + '<enter>', 'c', '^[[2J^[[5;10Hhere'])
    ok(s[3].split('\n')[4].startswith(' ' * 9 + 'here'), s[2], s[3])


def doorway_is_switched_from_afar(b):
    s = b.run([open_port(b), 'go', '<altz>', ''], peer=lambda new: b'\x1b[=255h' if b'go' in new else None)
    ok(b'\x00\x2c' in b.got, b.got)


def remote_printing_goes_to_a_file(b):
    b.put('RETERM.CFG', 'REMOTE_PRINT=1\nPRINT_FILE=PAPER.TXT\n')
    s = b.run([open_port(b), 'go', ''], peer=lambda new: b'on \x1b[5iprinted\r\n\x1b[4ion again' if b'go' in new else None)
    ok(b.get('PAPER.TXT') == 'printed\r\n' and 'on on again' in s[3], repr(b.get('PAPER.TXT')), s[3])


def scrambled_log_can_be_read(b):
    b.put('RETERM.CFG', 'CRYPT_LOG=1\nEDITOR=REM\n')
    b.put('RETERM.FON', BOOK)
    b.run(['<altd><enter>', '', '<alth>', ''], peer=modem({b'111': b'\r\nCONNECT 9600\r\n'}))
    log = b.get('USAGE.LOG')
    ok('ALPHA' not in log and '~' in log, log)
    s = b.run(['<altf>', '', '<esc>'])
    rows = s[2].split('\n')
    n = next(i for i, x in enumerate(rows) if 'USAGE.LOG' in x)
    first = next(i for i, x in enumerate(rows) if 'Name  ' in x) + 1
    s = b.run(['<altf><home>' + '<down>' * (n - first) + 'v', '<esc><esc>'])
    ok('ALPHA' in s[1], s[1])


def quick_bar_dials_in_one_line(b):
    b.put('RETERM.CFG', 'QUICK_BAR=1\n')
    b.put('RETERM.FON', BOOK)
    s = b.run(['<altd><enter>', '', '<esc>'], peer=modem({b'99': b''}))
    ok('Dialing ALPHA' in s[2].split('\n')[0] and 'AutoDialer' not in s[2], s[2])
    ok(b'ATDT111\r' in b.got, b.got)


def capture_line_ends_are_changed(b):
    b.put('RETERM.CFG', 'ASC_RCR=1\nASC_RLF=3\n')
    b.run(['<altl>', 'go', '', '<altl>'], peer=lambda new: b'one\r\ntwo\n' if b'go' in new else None)
    ok('one\r\ntwo\r\n' in b.get('CAPTURE.TXT'), repr(b.get('CAPTURE.TXT')))


def macros_set_the_screen_and_directory(b):
    b.put('SNAP.END', '')
    os.makedirs(b.dir + '/SUB')
    b.put('SUB/GO.BAT', 'cd > C:\\WHERE.TXT\n')
    b.put('RETERM.CFG', 'KEYRUN2=C:\\SUB\\GO.BAT !CD!50\n')
    s = b.run(['<hold_ctrlshift><ctrlf2>', '<hold_none>', '<altd>'])
    ok('\\SUB' in b.get('WHERE.TXT'), b.get('WHERE.TXT'))
    ok('Private phonebook' in s[3], s[3])


def exit_file_ends_it(b):
    b.put('SNAP.END', '')
    b.put('RETERM.CFG', 'EXIT_FILE=STOP.NOW\nKEYRUN2=ECHO 7 > STOP.NOW\n')
    s = b.run(['<hold_ctrlshift><ctrlf2>', '<hold_none>', '', '', '', '', '<altd>'])
    ok('Private phonebook' not in s[7], s[7])


def downloads_are_sorted_by_kind(b):
    os.makedirs(b.dir + '/PICS')
    b.put('A.GIF', 'x')
    b.put('B.TXT', 'x')
    b.put('RETERM.CFG', 'WILD1=*PICTURES\nWILDDIR1=PICS\n')
    b.run(['<altm><down><down><down><down><enter>', 'y', ''])
    ok(os.path.exists(b.dir + '/PICS/A.GIF') and os.path.exists(b.dir + '/B.TXT'), os.listdir(b.dir))


def file_lists_are_searched(b):
    os.makedirs(b.dir + '/FILELIST')
    b.put('FILELIST/BIG.LST', 'ONE.ZIP  100 a game\nTWO.ZIP  200 a tool\nTHREE.ARJ 300 a game too\n')
    s = b.run(['<altf6>', 'f', '<enter>', 'game<enter>', ' ', '<esc>'])
    ok('ONE.ZIP' in s[4] and 'THREE.ARJ' in s[4] and 'TWO.ZIP' not in s[4], s[4])
    ok('ONE.ZIP' in s[6], s[6])


def privacy_drops_the_call(b):
    n = []

    def peer(new):
        if b'ATZ' in new and not n:
            n.append(1)
            return b'\r\nRING\r\n' * 5
        return None
    b.run([open_port(b) + '<altm>' + '<down>' * 12 + '<enter>', '', '', ''], peer=peer)
    ok(b'ATH1\r' in b.got and b'ATH0\r' in b.got, b.got)


def voice_call_is_timed(b):
    b.put('RETERM.FON', BOOK)
    s = b.run(['<altd>l', ' ', '', '<esc>', '<esc>'], peer=lambda new: None)
    ok('Pick up the phone' in s[1], s[1])
    ok(b'ATDT111;\r' in b.got and b'ATH\r' in b.got, b.got)
    ok('Voice call to ALPHA' in b.get('USAGE.LOG') and '|1,' in b.get('RETERM.FON'), b.get('USAGE.LOG'), b.get('RETERM.FON'))


# ---- long addresses ----

LONG = '64vintageremixbbs.dyndns.org:6400'
FULL = 'a-very-long-name.of-a-board.somewhere.example.com:65000'     # 55, the most that fits


def long_address_is_typed_saved_and_dialed(b):
    s = b.run([open_port(b) + '<altd>a', 'Long<down>' + FULL + 'xyz', '<f10>', '<enter>', '', '<esc>'],
              peer=modem({b'none': b''}))
    ok(len(FULL) == 55 and FULL in s[2] and FULL + 'x' not in s[2], s[2])
    ok('Long|' + FULL + '|1|' in b.get('RETERM.FON'), b.get('RETERM.FON'))
    ok(FULL[:40] + '...' in s[3], s[3])
    ok('AutoDialer' in s[5] and FULL in s[5], s[5])
    ok(b'ATDT' + FULL.encode() + b'\r' in b.got, b.got)


def long_address_is_whole_in_the_directory(b):
    b.put('RETERM.FON', 'REMIX|%s|1|19200|8N1|ANSI||||\n%s' % (LONG, BOOK))
    s = b.run(['<altd>', 'e', '<esc>', 'f', '6400<enter>'])
    ok(LONG in s[1] and '19200 8-N-1' in s[1], s[1])
    ok(LONG in s[2], s[2])
    s = b.run(['<altd>', 'l', '<esc>'], peer=lambda new: None)
    ok(LONG in s[2] and b'ATDT' + LONG.encode() + b';\r' in b.got, s[2], b.got)


def new_entry_takes_the_port_settings(b):
    b.put('RETERM.CFG', 'PORT=3\nBAUD=115200\nLINE=7E1\n')
    b.put('IN.CSV', 'Plain,42\n')
    b.run([open_port(b) + '<altd>a', 'New<down>127.0.0.1:23', '<f10>', 'i' + '<down>' * 3 + '<enter>', '<bs>' * 9 + 'IN.CSV<enter>', '<esc>'])
    t = b.get('RETERM.FON')
    ok('New|127.0.0.1:23|3|115200|7E1|' in t and 'Plain|42|3|115200|7E1|' in t, t)


def upload_offer_stays_away_after_esc(b):
    """A receiver repeats that it is ready; Esc must end that, not bring the question back."""
    sent = []

    def peer(new):
        if b'\x18' * 5 in b.got or len(sent) > 60:
            return None
        sent.append(1)
        return b'**\x18B0100000023be50\r\n\x11'
    s = b.run([open_port(b), '', '<esc>', '', '<altd>'], peer=peer)
    ok(any('File to upload' in x for x in s[:3]), s[0], s[2])
    ok(b'\x18' * 8 in b.got, b.got)
    ok('File to upload' not in s[4] and 'Private phonebook' in s[5], s[4], s[5])


def memory_goes_back_to_dos(b):
    """The file manager's lists must not stay with RETERM, or a real COMMAND.COM no longer fits."""
    s = b.run(['<altu>', '<esc><altf>', '<esc>', '<altu>', '<esc>'])
    free = [int(x.split('Free memory ')[1].split('kb')[0]) for x in (s[1], s[4])]
    ok(free[1] >= free[0] - 2, free, s[4])


def big_shell_swaps_reterm_out(b):
    """A shell that needs more than what is free starts all the same, and RETERM is back after it."""
    code = bytes.fromhex('0E1FB43C31C9BA1800CD2189C3B43ECD21B8004CCD21') + b'\0\0' + b'BIG.OK\0'
    size = 32 + len(code)
    head = b'MZ' + b''.join(v.to_bytes(2, 'little') for v in (size, 1, 0, 2, 0x3800, 0xFFFF, 0, 0x400, 0, 0, 0, 0x1C, 0))
    open(b.dir + '/BIG.EXE', 'wb').write(head.ljust(32, b'\0') + code)
    s = b.run(['<altj>', '', '<altd>', '<esc>'], before='SET COMSPEC=C:\\BIG.EXE')
    ok(os.path.exists(b.dir + '/BIG.OK') and 'Private phonebook' in s[3], os.listdir(b.dir), s[2], s[3])


def long_address_is_dialed_by_hand(b):
    s = b.run([open_port(b) + '<altd>m', '<enter>', LONG + '<enter>', '', '<esc>'], peer=modem({b'none': b''}))
    ok(b'ATDT' + LONG.encode() + b'\r' in b.got, b.got, s[2], s[3])


def global_dashes_leave_addresses_alone(b):
    b.put('RETERM.FON', 'NET|a-net-online.lol:1337|1|19200|8N1|ANSI||||\nHOME|45-123|1|19200|8N1|ANSI||||\n')
    b.run(['<altd>', 'g' + '<down>' * 11 + '<enter>', '<esc>', 'v', '<esc>'])
    t = b.get('RETERM.FON')
    ok('NET|a-net-online.lol:1337|' in t and 'HOME|45123|' in t, t)


def lists_carry_long_addresses(b):
    rows = ['NAME                     ADDRESS', 'Remix                    ' + 'bbs.nodigits.example.com']
    b.put('BBSLIST.TXT', '\n'.join(rows) + '\n')
    b.put('IN.CSV', 'Vintage,%s,19200\n' % LONG)
    b.run(['<altd>', 'i<enter>', '<down>' * 3 + '<enter>', '<bs>' * 5 + '26-70<enter>', '<up>' * 3 + '<enter>',
           'i' + '<down>' * 3 + '<enter>', '<bs>' * 9 + 'IN.CSV<enter>',
           'i' + '<down>' * 5 + '<enter>', '<bs>' * 3 + 'OUT.TXT<enter>', '<esc>'])
    t = b.get('RETERM.FON')
    ok('Remix|bbs.nodigits.example.com|' in t and 'Vintage|%s|' % LONG in t and 'NAME' not in t, t)
    out = b.get('OUT.TXT').splitlines()
    ok(LONG in out[1] and out[0].index('19200') == out[1].index('19200'), out)


# ---- faxes ----

class FaxModem:
    """A Class 2 modem with a fax machine on the other end."""

    def __init__(self, page=None):
        self.buf, self.log, self.pages, self.page = b'', [], [], page
        self.data = self.sending = False

    def __call__(self, new):
        self.buf += new
        if self.data:
            end = self.buf.find(b'\x10\x03')
            while end > 0 and self.buf[:end + 1].endswith(b'\x10\x10') and (len(self.buf[:end + 1]) - len(self.buf[:end + 1].rstrip(b'\x10'))) % 2 == 0:
                end = self.buf.find(b'\x10\x03', end + 1)
            if end < 0:
                return self.keep()
            self.pages.append(self.buf[:end].replace(b'\x10\x10', b'\x10'))
            self.buf, self.data = self.buf[end + 2:], False
            return b'\r\nOK\r\n'
        if self.sending:
            if b'\x12' not in self.buf:
                return self.keep()
            self.buf, self.sending = b'', False
            return self.page.replace(b'\x10', b'\x10\x10') + b'\x10\x03\r\n+FPTS:1,100\r\n+FET:2\r\n\r\nOK\r\n'
        if b'\r' not in self.buf:
            return self.keep()
        line, self.buf = self.buf.split(b'\r', 1)
        line = line.strip().decode('latin1')
        self.log.append(line)
        if line.startswith('ATDT'):
            return b'\r\n+FCON\r\n+FCSI:"OTHER END"\r\n+FDIS:1,5,0,2,0,0,0,0\r\n+FDCS:0,5,0,2,0,0,0,0\r\n\r\nOK\r\n'
        if line == 'ATA':
            return b'\r\n+FCON\r\n+FTSI:"SENDER 42"\r\n+FDCS:0,5,0,2,0,0,0,0\r\n\r\nOK\r\n'
        if line == 'AT+FDT':
            self.data = True
            return b'\r\nCONNECT\r\n\x11'
        if line == 'AT+FDR' and self.page and not any(x == 'page' for x in self.log):
            self.log.append('page')
            self.sending = True
            return b'\r\n+FCFR\r\nCONNECT\r\n'
        if line == 'AT+FDR':
            return b'\r\n+FHNG:0\r\n\r\nOK\r\n'
        if line == 'AT+FET=2':
            return b'\r\n+FPTS:1\r\n+FHNG:0\r\n\r\nOK\r\n'
        if line == 'AT+FET=0':
            return b'\r\n+FPTS:1\r\n\r\nOK\r\n'
        return b'\r\nOK\r\n'

    def keep(self):
        return KEEP


KEEP = cs.KEEP


def fax_is_sent(b):
    m = FaxModem()
    b.put('RETERM.CFG', 'EDITOR=REM\nFAX_ID=MY STATION\nBAUD=19200\n')
    b.put('QUICK.TXT', 'Hello fax\n' + 'line\n' * 70)
    b.run(['<altf12><down><down><enter>', '<enter>n', '', '', '<enter>', 'Bob<enter>', '5551234<enter>'] + [''] * 12, peer=m)
    ok('ATDT5551234' in m.log and 'AT+FLID="MY STATION"' in m.log, m.log)
    ok(len(m.pages) == 2, len(m.pages), m.log)
    rows = [g3.dec(p) for p in m.pages]
    ok(len(rows[0]) == 66 * 16, [len(r) for r in rows])
    ok(any(len(r) > 1 for r in rows[0][32:48]), 'the first line of text is empty')
    made = g3.tiff(open(b.dir + '/FAX/OUT/SEND.TIF', 'rb').read())
    ok([r for _, r in made] == rows, 'the file and what was sent differ')
    ok('Sent to 5551234, 2 pages' in b.get('FAX.LOG'), b.get('FAX.LOG'))


def fax_is_received_printed_and_viewed(b):
    want = [[0] * n + [1] * 60 + [0] * (1728 - 60 - n) for n in range(100, 1500, 12)]
    m = FaxModem(g3.enc(want, 1728))
    b.put('RETERM.CFG', 'FAX_PRINT=PAPER.PCL\nFAX_AUTO_PRINT=1\n')
    s = b.run(['<altf12><down><enter>', '', '', '', '', '', '', '<esc><altf12><up><up><up><up><up><up><up><enter>', '<enter>', '', '<esc>', '<esc><altd>'], peer=m)
    d = os.listdir(b.dir + '/FAX/IN') if os.path.isdir(b.dir + '/FAX/IN') else []
    ok(len(d) == 1, d, m.log, s[7])
    tags, rows = g3.tiff(open(b.dir + '/FAX/IN/' + d[0], 'rb').read())[0]
    ok(tags[257] == len(want) and len(rows) == len(want), tags, len(rows))
    ok(all(r[0] == n and r[1] == 60 for r, n in zip(rows, range(100, 1500, 12))), rows[:3])
    paper = open(b.dir + '/PAPER.PCL', 'rb').read()
    ok(paper.startswith(b'\x1bE\x1b*t100R') and paper.count(b'\x1b*b') >= len(want), paper[:40])
    ok('SENDER 42' in b.get('FAX.LOG'), b.get('FAX.LOG'))
    ok('Private phonebook' in s[12], s[12])


def host_mode_takes_a_fax(b):
    want = [[0] * n + [1] * 60 + [0] * (1728 - 60 - n) for n in range(100, 1500, 20)]
    m = FaxModem(g3.enc(want, 1728))
    rung = []

    def peer(new):
        if not rung and b'ATS0=0' in b.got:
            rung.append(1)
            return b'\r\nOK\r\n\r\nRING\r\n'
        if not rung:
            return None
        return m(new) if b'ATA' in b.got else KEEP
    os.makedirs(b.dir + '/HOST')
    b.put('HOST/RETERM.HST', 'FAXRECEIVE 1\n')
    b.put('RETERM.CFG', 'PORT=1\n')
    s = b.run([''] * 9, peer=peer, args='/HOST')
    d = os.listdir(b.dir + '/FAX/IN') if os.path.isdir(b.dir + '/FAX/IN') else []
    ok(len(d) == 1, d, m.log, b.got, s[8])
    ok(len(g3.tiff(open(b.dir + '/FAX/IN/' + d[0], 'rb').read())[0][1]) == len(want))


def external_protocol_sends_files(b):
    b.put('SNAP.END', '')
    b.put('RETERM.PRO', 'PROTO 3\nNAME Fake\nFILE FAKE.BAT\nUPLOAD !P !F !@\nKEY F\nBATCH 1\n')
    b.put('FAKE.BAT', 'echo %1 %2 >> RAN.TXT\nif exist RETERM.LST type RETERM.LST >> RAN.TXT\n')
    b.put('A1.TXT', 'x')
    s = b.run([open_port(b), '<pgup>', 'f', '<home> <enter>', '', '<altd>'], peer=lambda new: None)
    ok('1 C:\\A1.TXT' in b.get('RAN.TXT') and b.get('RAN.TXT').count('A1.TXT') == 2, b.get('RAN.TXT'), s[3], s[4])
    ok('Private phonebook' in s[6], s[6])


def files_are_encrypted_and_back(b):
    text = 'a secret line of text\r\n' * 90
    os.makedirs(b.dir + '/D')
    b.put('D/PLAIN.TXT', text.replace('\r', ''))
    s = b.run(['<altf12><up><up>', '<enter>', '<enter>', '<enter>', '<down><enter>', 'tiger<enter>', '', '<esc>'])
    now = open(b.dir + '/D/PLAIN.TXT', 'rb').read()
    ok(now.startswith(b'RTX1') and b'secret' not in now and len(now) == len(text) + 20, now[:40], s[3], s[4], s[6])
    s = b.run(['<altf12><up><up>', '<enter>', '<down><enter>', '<enter>', '<down><enter>', 'tiger<enter>', '', '<esc>'])
    ok(b.get('D/PLAIN.TXT') == text, b.get('D/PLAIN.TXT')[:60], s[6])


def full_directory_says_so(b):
    """Opened from the fax menu, where memory is short and the lists shrink."""
    os.makedirs(b.dir + '/D')
    for i in range(1010):
        open(b.dir + '/D/F%04d.X' % i, 'w').close()
    s = b.run(['<altf12><up><up>', '<enter>', '<enter>', '<enter>', '', '<end>', '<esc>'])
    row = s[4].split('\n')[2]
    shown = int(row.split('First ')[1].split()[0]) if 'First ' in row else 0
    ok(100 <= shown <= 1000, row, s[4])
    ok('F%04d.X' % (shown - 1) in s[6] and 'Fax manager' in s[7], s[6], s[7])


CASES = []
for n, f in list(globals().items()):
    code = getattr(f, '__code__', None)
    if code and f.__module__ == __name__ and code.co_argcount == 1 and code.co_varnames[0] == 'b':
        CASES.append(f)

if __name__ == '__main__':
    cs.CASES = CASES
    cs.BASE, cs.PORTS = 'ft', 23800
    cs.main()
