#!/usr/bin/env python3
"""Tests of nogps_replay.py: the input made from the SQLite database is the one made from the text of the log."""

import argparse
import contextlib
import io
import os
import re
import tempfile
import unittest

import nogps_db
import nogps_replay

DAY = '2026-11-22'
# The phone is at UTC+2: the clock of its log is 2 hours ahead of the ms= of the lines.
OFFSET_MS = 2 * 3600_000
MIDNIGHT = nogps_db.local_ms(DAY, '000000') - OFFSET_MS
LOGGED = 'logs/Pixel_7-a3f9/%s/180000.log' % DAY


def at(clock):
    """The local time "HH:MM:SS.mmm" as ms of the day."""
    h, m, rest = clock.split(':')
    s, ms = rest.split('.')
    return ((int(h) * 60 + int(m)) * 60 + int(s)) * 1000 + int(ms)


def line(clock, function, body):
    """A line of the core as Android writes it, with the ms= of the head at the same moment as the clock."""
    return '11-22 %s (main) I/OMcore: nogps/engine.cpp:1 %s(): %s' % (clock, function, body.replace(
        '@', str(MIDNIGHT + at(clock))))


def plain(clock, function, body):
    return '11-22 %s (main) D/OrganicMaps: OrganicMaps.java:168 %s(): %s' % (clock, function, body)


def trip(second, gps=True):
    clock = '18:00:%02d.500' % second
    fix = 'gps=48.410000,35.070000/5.0/36.0/90.0/0.10/3.0 ' if gps else ''
    return line(clock, 'LogTrip',
                'TRIP ms=@ src=INERTIAL pos=48.410000,35.070000 acc=10 bear=90 age=0.1 %sspoofed=0 gpsst=GOOD '
                'speed=36 link=BLE/CONNECTED bf=17 markAge=3.5 hdg=90/GYRO road=1' % fix)


def box_data(second):
    clock = '18:00:%02d.000' % second
    return [line(clock, 'OnMotion', 'GYRO ms=@ %.2f 0.10 0.20 0.30 0.40 0.50 10 11 12 13 14' % (12.5 + 1.5 * second)),
            line(clock, 'OnData', 'ACCB ms=@ ' + ' '.join(['0.10,0.00,9.80,0.5'] * 5))]


def make_log():
    header = 'LOGFMT 2 ms=%d phone=Pixel_7-a3f9 trip=180000 app=2026.11.22-3-Google build=26112203 commit=abcdef12 ' \
             'om=2026.10.27-10' % (MIDNIGHT + at('18:00:00.000'))
    lines = [header,
             plain('18:00:00.100', 'initNativePlatform', 'Apk path = /data/app/x'),
             line('18:00:00.200', 'Start', 'ACTION start ms=@ Start'),
             line('18:00:00.250', 'LogCalibration', 'CALIBRATION ms=@ car=AAAA scale=0.997 factor=1000.0:1100.0 '
                  'unit=0.0:783.1:0'),
             line('18:00:00.300', 'OnBleState', 'ACTION ble_state ms=@ Bluetooth = CONNECTED bond lost = 0'),
             line('18:00:00.320', 'OnInfo', 'ACTION box_info ms=@ Box AAAA firmware = 0.6.1 esp32s3 s3zero R1 '
                  'updates = 1')]
    for second in range(3, 21):
        lines += box_data(second)
        lines.append(trip(second))
    lines += [
        line('18:00:05.200', 'PutMark', 'ACTION tap ms=@ by=user tap = ms::LatLon(48.41, 35.07) location = '
             'ms::LatLon(48.411, 35.071) bearing = 45 heading was = 40'),
        line('18:00:06.200', 'SetGpsDisabled', 'ACTION gps_off ms=@ disabled=1 by=user GPS ignored by the user = 1'),
        line('18:00:07.200', 'SetManualMode', 'ACTION manual ms=@ enabled=1 by=user Manual mode = 1'),
        # The core turns the manual mode on by itself: the replay does it again, it is not an action.
        line('18:00:08.200', 'X', 'EVENT manual_by_itself ms=@ Entering the manual mode: the road is lost'),
        line('18:00:08.201', 'SetManualMode', 'ACTION manual ms=@ enabled=1 by=core Manual mode = 1'),
        line('18:00:09.200', 'SetState', 'Routing session state: RouteBuilding'),
        line('18:00:09.200', 'SetState', 'ACTION route ms=@ Route state = RouteBuilding was NoValidRoute'),
        line('18:00:09.400', 'CalculateRoute', 'Calculating the route of direct length 1500 m. checkpoints: '
             'Checkpoints(ms::LatLon(48.41, 35.07); ms::LatLon(48.42, 35.08); passed: 0) startDirection: x'),
        line('18:00:10.200', 'EnableFollowMode', 'Routing enables a following mode, state = RouteNotStarted'),
        line('18:00:10.200', 'SetState', 'ACTION route_follow ms=@ Route state = OnRoute was RouteNotStarted'),
        # A rebuilt route is followed again by itself.
        line('18:00:11.200', 'SetState', 'ACTION route ms=@ Route state = RouteRebuilding was OnRoute'),
        line('18:00:11.800', 'SetState', 'ACTION route_follow ms=@ Route state = OnRoute was RouteNotStarted'),
        line('18:00:12.200', 'Reverse', 'ACTION reverse ms=@ Reversed the car to 270'),
        line('18:00:13.200', 'Shift', 'ACTION shift ms=@ m=-3 Moved the position by -3 m, bearing = 90'),
        line('18:00:14.200', 'SwitchMark', 'ACTION switch_mark ms=@ Switching the mark'),
        # The car of another box: its values are taken before its I record.
        line('18:00:15.100', 'OnInfo', 'ACTION box_info ms=@ Box BBBB firmware = 0.6.1 esp32s3 s3zero R1 updates = 1'),
        line('18:00:15.102', 'LogCalibration', 'CALIBRATION ms=@ car=BBBB table=1:2:3 factor=900.0:950.0'),
        line('18:00:18.200', 'SetState', 'Routing session state: NoValidRoute'),
        line('18:00:18.200', 'SetState', 'ACTION route ms=@ Route state = NoValidRoute was OnRoute'),
        line('18:00:20.800', 'Stop', 'ACTION stop ms=@ Stop'),
    ]
    return lines


class ReplayInputTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.path = os.path.join(self.dir.name, LOGGED)

    def write_log(self, lines):
        os.makedirs(os.path.dirname(self.path))
        with open(self.path, 'w', encoding='utf-8') as f:
            f.write('\n'.join(lines) + '\n')

    def args(self, name, **kwargs):
        return argparse.Namespace(logs=[self.path], day='11-22', start=None, end=None, no_taps=False, no_route=False,
                                  fresh=False, output=os.path.join(self.dir.name, name), **kwargs)

    def inputs(self, lines=None):
        """The records made from the text and from the database of the same log."""
        self.write_log(lines or make_log())
        ((db, _),) = nogps_db.import_tree([os.path.join(self.dir.name, 'logs')], os.path.join(self.dir.name, 'db'))
        text, db_args = self.args('text.txt'), self.args('db.txt')
        with contextlib.redirect_stdout(io.StringIO()):
            nogps_replay.make_input(text)
            nogps_replay.make_input_db(db_args, db)
        self.text_source, self.db_source = text.calibration_source, db_args.calibration_source
        with open(text.output) as f, open(db_args.output) as g:
            return f.read().splitlines(), g.read().splitlines()

    def test_the_database_makes_the_input_of_the_text(self):
        text, db = self.inputs()
        self.assertEqual(db, text)
        self.assertGreater(len(db), 100)

    def test_records_of_what_the_user_did(self):
        _, db = self.inputs()
        kinds = {}
        for record in db:
            kinds.setdefault(record[0], []).append(record)
        start = at('18:00:00.200')
        self.assertIn('S %d 2' % (start - 100), kinds['S'])
        self.assertIn('S %d 1' % start, kinds['S'])
        self.assertIn('S %d 0' % at('18:00:20.800'), kinds['S'])
        self.assertEqual(kinds['T'], ['T %d 48.41 35.07' % at('18:00:05.200')])
        self.assertEqual(kinds['H'], ['H %d 45' % at('18:00:05.200')])
        self.assertEqual(kinds['X'], ['X %d 1' % at('18:00:06.200')])
        # The manual mode of the core is not an action of the user.
        self.assertEqual(kinds['A'], ['A %d 1' % at('18:00:07.200')])
        self.assertEqual(kinds['R'], ['R %d' % at('18:00:12.200')])
        self.assertEqual(kinds['M'], ['M %d -3' % at('18:00:13.200')])
        self.assertEqual(kinds['W'], ['W %d' % at('18:00:14.200')])

    def test_gps_ignored_since_the_day_before_is_off_from_the_first_record(self):
        # The application lived through the night: no ACTION gps_off, only the plain line of every fix it ignores.
        lines = [l for l in make_log() if 'gps_off' not in l and 'ACTION start' not in l and 'initNative' not in l]
        lines[3:3] = [line('18:00:03.600', 'OnFix', 'GPS is disabled, ignoring ms::LatLon(48.41, 35.07)')]
        lines += [line('18:00:21.000', 'OnFix', 'GPS is disabled, ignoring ms::LatLon(48.41, 35.07)')]
        text, db = self.inputs(lines)
        self.assertEqual([r for r in text if r[0] == 'X'], [r for r in db if r[0] == 'X'])
        self.assertEqual([r for r in db if r[0] == 'X'], ['X %d 1' % at('18:00:01.000')])

    def test_gps_ignored_since_the_day_before_stays_off_when_it_is_switched_later_too(self):
        lines = [l for l in make_log() if 'gps_off' not in l and 'ACTION start' not in l and 'initNative' not in l]
        lines[3:3] = [line('18:00:03.600', 'OnFix', 'GPS is disabled, ignoring ms::LatLon(48.41, 35.07)')]
        lines += [line('18:00:19.000', 'SetGpsDisabled', 'ACTION gps_off ms=@ disabled=0 by=restore GPS ignored by the user = 0')]
        text, db = self.inputs(lines)
        self.assertEqual([r for r in text if r[0] == 'X'], [r for r in db if r[0] == 'X'])
        self.assertEqual([r for r in db if r[0] == 'X'][0], 'X %d 1' % at('18:00:01.000'))

    def test_the_route_of_the_user_is_asked_for_and_followed_once(self):
        _, db = self.inputs()
        routes = [r for r in db if r[0] in 'NF']
        self.assertEqual(routes, ['N %d 48.41 35.07 48.42 35.08' % at('18:00:09.200'),
                                  'F %d 1' % at('18:00:10.200'), 'F %d 0' % at('18:00:18.200')])

    def test_no_route_leaves_the_routes_out(self):
        self.write_log(make_log())
        ((db, _),) = nogps_db.import_tree([os.path.join(self.dir.name, 'logs')], os.path.join(self.dir.name, 'db'))
        args = self.args('no-route.txt', )
        args.no_route = True
        with contextlib.redirect_stdout(io.StringIO()):
            nogps_replay.make_input_db(args, db)
        with open(args.output) as f:
            self.assertEqual([r for r in f.read().splitlines() if r[0] in 'NF'], [])

    def test_a_gap_of_the_box_over_10_s_is_driven_at_the_speed_of_the_trip_lines(self):
        # Box data at 3 s and 4 s, then none until 24 s, while the TRIP lines say 36 km/h.
        lines = make_log()[:6]
        for second in range(3, 26):
            if second in (3, 4, 24, 25):
                lines += box_data(second)
            lines.append(trip(second))
        lines.append(line('18:00:26.000', 'Stop', 'ACTION stop ms=@ Stop'))
        text, db = self.inputs(lines)
        self.assertEqual(db, text)
        filled = [r.split() for r in text if r.startswith('B ') and at('18:00:04.500') < int(r.split()[1]) <
                  at('18:00:23.100')]
        self.assertGreaterEqual(len(filled), 90)
        self.assertTrue(all(r[4] == '36' for r in filled), filled)

    def test_a_gap_of_the_box_over_10_s_with_a_short_driving_edge_is_not_driven(self):
        # The TRIP lines say 36 km/h for 2 s of the 20 s gap and 0 after: a stop with a stray driving edge.
        lines = make_log()[:6]
        for second in range(3, 26):
            if second in (3, 4, 24, 25):
                lines += box_data(second)
            lines.append(trip(second).replace('speed=36', 'speed=36' if second < 7 else 'speed=0'))
        lines.append(line('18:00:26.000', 'Stop', 'ACTION stop ms=@ Stop'))
        text, db = self.inputs(lines)
        filled = [r.split() for r in text if r.startswith('B ') and at('18:00:04.500') < int(r.split()[1]) <
                  at('18:00:23.100')]
        self.assertTrue(all(r[4] == '0' for r in filled), filled)

    def test_a_gap_of_the_box_over_10_s_with_a_drive_before_a_stop_is_driven_there(self):
        # 8 s of 36 km/h, then a stand with no TRIP lines but the last ones.
        lines = make_log()[:6]
        for second in range(3, 26):
            if second in (3, 4, 24, 25):
                lines += box_data(second)
            if second < 12 or second > 22:
                lines.append(trip(second))
        lines.append(line('18:00:26.000', 'Stop', 'ACTION stop ms=@ Stop'))
        text, db = self.inputs(lines)
        filled = [r.split() for r in text if r.startswith('B ') and at('18:00:04.500') < int(r.split()[1]) <
                  at('18:00:23.100')]
        self.assertTrue(any(r[4] == '36' for r in filled), filled)
        self.assertTrue(any(r[4] == '0' for r in filled), filled)

    def test_a_gap_of_the_box_over_10_s_with_sparse_trip_lines_is_driven(self):
        # TRIP lines every 4 s say 36 km/h: the seconds between them are driving too, not stops.
        lines = make_log()[:6]
        for second in range(3, 26):
            if second in (3, 4, 24, 25):
                lines += box_data(second)
            if second % 4 == 0 and 4 <= second <= 24:
                lines.append(trip(second))
        lines.append(line('18:00:26.000', 'Stop', 'ACTION stop ms=@ Stop'))
        text, db = self.inputs(lines)
        filled = [r.split() for r in text if r.startswith('B ') and at('18:00:04.500') < int(r.split()[1]) <
                  at('18:00:23.100')]
        self.assertGreaterEqual(len(filled), 90)
        self.assertTrue(all(r[4] == '36' for r in filled), filled)

    def test_a_file_that_goes_on_has_no_start_of_the_application(self):
        lines = [l for l in make_log() if 'initNativePlatform' not in l]
        text, db = self.inputs(lines)
        self.assertEqual(db, text)
        # The file begins as the application keeps the car, not with the start of the application.
        self.assertNotIn('S %d 2' % at('18:00:00.200'), db)

    def test_the_calibration_of_each_box_comes_before_its_box(self):
        _, db = self.inputs()
        box_b = at('18:00:15.100')
        k = [i for i, r in enumerate(db) if r.startswith('K ')]
        self.assertEqual([db[i].split()[2] for i in k], ['car=AAAA', 'car=BBBB'])
        self.assertEqual(db[k[1]], 'K %d car=BBBB table=1:2:3 factor=900.0:950.0' % box_b)
        self.assertEqual(db[k[1] + 1], 'I %d BBBB' % box_b)
        # The first one is the car the file begins with, the unit of its speed is left out.
        self.assertEqual(db[k[0]].split()[3:], ['scale=0.997', 'factor=1000.0:1100.0'])
        self.assertEqual(self.db_source, 'log AAAA,BBBB')

    def test_a_trip_across_midnight_is_in_both_days(self):
        # The file of 23:30 on the 22nd goes on after midnight: its database is the one of the 22nd, and the 23rd has
        # no folder of its own.
        day22 = nogps_db.local_ms(DAY, '000000') - OFFSET_MS
        night = '11-%d %s (main) I/OMcore: nogps/engine.cpp:1 LogTrip(): '

        def late(date, clock, second):
            h, m, rest = clock.split(':')
            ms = day22 + (((date - 22) * 24 + int(h)) * 60 + int(m)) * 60000 + int(float(rest) * 1000)
            return (night % (date, clock)) + ('TRIP ms=%d src=INERTIAL pos=48.410000,35.070000 acc=10 bear=90 age=0.1 '
                                              'spoofed=0 gpsst=GOOD speed=36 link=BLE/CONNECTED bf=17 markAge=3.5 '
                                              'hdg=90/GYRO road=1' % ms)
        header = ('LOGFMT 2 ms=%d phone=Pixel_7-a3f9 trip=233000 app=2026.11.22-3-Google build=26112203 '
                  'commit=abcdef12 om=2026.10.27-10' % (day22 + at('23:30:00.000')))
        lines = [header, late(22, '23:59:58.500', 0), late(23, '00:00:02.500', 0)]
        folder = os.path.join(self.dir.name, 'logs/Pixel_7-a3f9/%s' % DAY)
        os.makedirs(folder)
        path = os.path.join(folder, '233000.log')
        with open(path, 'w', encoding='utf-8') as f:
            f.write('\n'.join(lines) + '\n')
        nogps_db.import_tree([os.path.join(self.dir.name, 'logs')], os.path.join(self.dir.name, 'db'))
        paths = nogps_replay.db_of(os.path.join(self.dir.name, 'db'), 'Pixel_7-a3f9', [path], '11-23')
        self.assertEqual([os.path.basename(p) for p in paths], ['Pixel_7-a3f9-%s.sqlite' % DAY])
        for day, expected in (('11-22', at('23:59:58.500')), ('11-23', at('00:00:02.500'))):
            databases = nogps_replay.db_of(os.path.join(self.dir.name, 'db'), 'Pixel_7-a3f9', [path], day)
            src = nogps_replay.collect_db(databases, day)
            self.assertEqual([t['ms'] for t in src.trips], [expected])

    def test_the_gps_signals_of_both_databases_of_a_day_are_kept(self):
        day22 = nogps_db.local_ms(DAY, '000000') - OFFSET_MS
        prefix = '11-%d %s (main) I/OMcore: nogps/engine.cpp:1 %s(): '

        def line(date, clock, what, body):
            h, m, rest = clock.split(':')
            ms = day22 + (((date - 22) * 24 + int(h)) * 60 + int(m)) * 60000 + int(float(rest) * 1000)
            return (prefix % (date, clock, what)) + body % ms
        trip = ('TRIP ms=%d src=INERTIAL pos=48.410000,35.070000 acc=10 bear=90 age=0.1 spoofed=0 gpsst=GOOD '
                'speed=36 link=BLE/CONNECTED bf=17 markAge=3.5 hdg=90/GYRO road=1')
        signal = 'EVENT gps_signal ms=%d from=GOOD to=NONE GPS signal GOOD -> NONE'
        for date, name, start in ((22, '233000', '23:30:00.000'), (23, '000500', '00:05:00.000')):
            header = ('LOGFMT 2 ms=%d phone=Pixel_7-a3f9 trip=%s app=2026.11.22-3-Google build=26112203 '
                      'commit=abcdef12 om=2026.10.27-10'
                      % (day22 + at(start) + (date - 22) * 86400000, name))
            # Both signals are after midnight, the first one in the file of the 22nd.
            clock = '00:10:00.500' if date == 22 else '00:20:00.500'
            lines = [header, line(date, '23:59:58.500', 'LogTrip', trip) if date == 22 else
                     line(date, clock, 'LogTrip', trip), line(23, clock, 'LogStateChanges', signal)]
            folder = os.path.join(self.dir.name, 'logs/Pixel_7-a3f9/2026-11-%d' % date)
            os.makedirs(folder)
            with open(os.path.join(folder, name + '.log'), 'w', encoding='utf-8') as f:
                f.write('\n'.join(lines) + '\n')
        nogps_db.import_tree([os.path.join(self.dir.name, 'logs')], os.path.join(self.dir.name, 'db'))
        path = os.path.join(self.dir.name, 'logs/Pixel_7-a3f9/2026-11-23/000500.log')
        databases = nogps_replay.db_of(os.path.join(self.dir.name, 'db'), 'Pixel_7-a3f9', [path], '11-23')
        self.assertEqual(len(databases), 2)
        src = nogps_replay.collect_db(databases, '11-23')
        self.assertEqual(len(src.gps_signals), 2)

    def test_a_day_folder_that_cannot_tell_the_offset_borrows_the_one_of_the_day_before(self):
        day22 = nogps_db.local_ms(DAY, '000000') - OFFSET_MS
        prefix = '11-%d %s (main) I/OMcore: nogps/engine.cpp:1 %s(): '
        trip = ('TRIP ms=%d src=INERTIAL pos=48.410000,35.070000 acc=10 bear=90 age=0.1 spoofed=0 gpsst=GOOD '
                'speed=36 link=BLE/CONNECTED bf=17 markAge=3.5 hdg=90/GYRO road=1')
        # The 23rd holds only the continued file, named by the start of the trip on the 22nd: its name and its ms
        # are far apart, so that day alone tells no offset.
        for date, name, start, ms in ((22, '233000', '23:30:00.000', day22 + at('23:30:00.000')),
                                      (23, '233000', '23:30:00.000', day22 + 86400000)):
            header = ('LOGFMT 2 ms=%d phone=Pixel_7-a3f9 trip=%s app=2026.11.22-3-Google build=26112203 '
                      'commit=abcdef12 om=2026.10.27-10' % (ms, name))
            lines = [header]
            if date == 23:
                lines.append((prefix % (23, '00:00:02.500', 'LogTrip')) + trip % (day22 + 86400000 + 2500))
            folder = os.path.join(self.dir.name, 'logs/Pixel_7-a3f9/2026-11-%d' % date)
            os.makedirs(folder)
            with open(os.path.join(folder, name + '.log'), 'w', encoding='utf-8') as f:
                f.write('\n'.join(lines) + '\n')
        nogps_db.import_tree([os.path.join(self.dir.name, 'logs')], os.path.join(self.dir.name, 'db'))
        path = os.path.join(self.dir.name, 'logs/Pixel_7-a3f9/2026-11-23/233000.log')
        for day in ('11-23',):
            databases = nogps_replay.db_of(os.path.join(self.dir.name, 'db'), 'Pixel_7-a3f9', [path], day)
            src = nogps_replay.collect_db(databases, day)
            self.assertEqual([t['ms'] for t in src.trips], [at('00:00:02.500')])

    def test_a_day_of_another_date_is_refused(self):
        self.write_log(make_log())
        ((db, _),) = nogps_db.import_tree([os.path.join(self.dir.name, 'logs')], os.path.join(self.dir.name, 'db'))
        args = self.args('x.txt')
        args.day = '11-24'
        with self.assertRaisesRegex(ValueError, 'not of the day 11-24'):
            nogps_replay.make_input_db(args, db)

    def test_the_database_of_a_day_is_found_by_the_day_folder(self):
        self.write_log(make_log())
        path = nogps_replay.db_of('db', 'Pixel_7-a3f9', [self.path], '11-22')
        self.assertEqual(path[-1], os.path.join('db', 'Pixel_7-a3f9-%s.sqlite' % DAY))
        with self.assertRaises(ValueError):
            nogps_replay.db_of('db', 'Pixel_7-a3f9', [self.path], '11-23')

    def test_run_tells_a_day_that_has_no_database(self):
        self.write_log(make_log())
        out = os.path.join(self.dir.name, 'out')
        os.makedirs(out)
        args = self.args('unused.txt', tool='tool', data_path='maps', resources_path='data', settings=None,
                         any_maps=True, db=os.path.join(self.dir.name, 'db'), phone='Pixel_7-a3f9', change=15)
        args.output = out
        day, stats, why, _ = nogps_replay.run_day(args, '11-22')
        self.assertEqual((day, stats), ('11-22', None))
        self.assertIn('Pixel_7-a3f9-%s.sqlite' % DAY, why)

    def test_the_compare_reads_the_database_as_it_reads_the_text(self):
        extra = [line('18:00:09.700', 'Bend', 'RULE bend_moved ms=@ kind=bend Bend: moved along the road by 20 m'),
                 line('18:00:09.800', 'Fork', 'RULE fork_branch ms=@ FORK the car goes along the branch 5 m aside'),
                 line('18:00:09.850', 'Turn', 'EVENT turn_not_at_crossing ms=@ Turn from 10 to 90 is not at a crossing: x'),
                 line('18:00:09.860', 'Mark', 'EVENT other_mark_added ms=@ Other mark added by the turn , 12 m aside'),
                 line('18:00:09.870', 'Route', 'ACTION route_alternative ms=@ The car is on the alternative route 1 at 3 m'
                                               ', following it'),
                 line('18:00:09.880', 'Route', 'RULE route_left_beside ms=@ The car drives along a road 9 m beside the '
                                               'route, the route is left'),
                 line('18:00:09.900', 'LogMapsVersion', 'MAPS ms=@ version=260714')]
        self.write_log(make_log() + extra)
        nogps_db.import_tree([os.path.join(self.dir.name, 'logs')], os.path.join(self.dir.name, 'db'))
        args = self.args('x.txt', db=os.path.join(self.dir.name, 'db'), phone='Pixel_7-a3f9')
        trips, others, _ = nogps_replay.read([self.path], '11-22')
        db_trips, db_others, _ = nogps_replay.read_db(args, '11-22')
        self.assertEqual(len(db_trips), len(trips))
        a = nogps_replay.compare_stats(trips, others, trips, others, 0, 86_400_000, 15)['events']
        b = nogps_replay.compare_stats(db_trips, db_others, trips, others, 0, 86_400_000, 15)['events']
        self.assertEqual(b, a)
        counts = {name: n for name, n, _ in b}
        self.assertEqual((counts['bend moved'], counts['seconds on another branch of a fork']), (1, 1))
        c = {name: (x, y) for name, x, y in nogps_replay.compare_stats(
            db_trips, db_others, trips, others, 0, 86_400_000, 15, db=True)['events']}
        self.assertEqual((c['bend moved'], c['seconds on another branch of a fork']), ((1, 1), (1, 1)))
        for name in ('turn not at a crossing', 'other mark added', 'alternative route followed',
                     'route left: the car on a road beside it'):
            self.assertEqual((counts[name], c[name]), (1, (1, 1)), name)
        self.assertNotIn('seconds paused', c)
        # A trip of a build older than the tags has no row of them on the day: the table leaves the event out.
        late = nogps_replay.DB_LATE_EVENTS
        old = [o for o in db_others if not any(re.search(p, o[1]) for n, p in nogps_replay.EVENTS if n in late)]
        untagged = nogps_replay.compare_stats(db_trips, old, trips, others, 0, 86_400_000, 15, db=True)
        self.assertNotIn('other mark added', [name for name, _, _ in untagged['events']])
        self.assertIn('bend moved', [name for name, _, _ in untagged['events']])
        self.assertIn(('other mark added', 1), untagged['left_out'])
        # A day with a late row anywhere keeps the 0 -> N of the others, also when the window has none.
        tagged = nogps_replay.compare_stats(db_trips, [o for o in db_others if 'Other mark' not in o[1]], trips,
                                            others, 0, 86_400_000, 15, db=True)
        self.assertIn(('other mark added', 0, 1), tagged['events'])
        self.assertEqual(nogps_replay.logged_map_versions(db_others), [['260714']])

    def test_the_route_rows_of_the_database_meet_the_session_lines_of_the_replay(self):
        db_others = [(1000, 'Route state = RouteBuilding was NoRoute', ''),
                     (2000, 'Route state = RouteRebuilding was RouteNeedRebuild', '')]
        replayed = [(1000, 'Routing session state: NoValidRoute -> RouteBuilding', ''),
                    (2000, 'Routing session state: RouteNeedRebuild -> RouteRebuilding', '')]
        events = nogps_replay.compare_stats([], db_others, [], replayed, 0, 86_400_000, 15, db=True)['events']
        counts = {name: (a, b) for name, a, b in events}
        self.assertEqual(counts['route asked for'], (1, 1))
        self.assertEqual(counts['route rebuilt: the car left it'], (1, 1))

    def test_the_db_folder_is_found_above_the_logs(self):
        self.write_log(make_log())
        self.assertIsNone(nogps_replay.default_db([self.path]))
        os.makedirs(os.path.join(self.dir.name, 'logs', 'db'))
        self.assertEqual(os.path.realpath(nogps_replay.default_db([self.path])),
                         os.path.realpath(os.path.join(self.dir.name, 'logs', 'db')))

    def test_run_refuses_a_day_on_other_maps_by_the_database(self):
        self.write_log(make_log() + [line('18:00:09.900', 'LogMapsVersion', 'MAPS ms=@ version=260714')])
        nogps_db.import_tree([os.path.join(self.dir.name, 'logs')], os.path.join(self.dir.name, 'db'))
        maps = os.path.join(self.dir.name, 'maps')
        os.makedirs(os.path.join(maps, '250101'))
        out = os.path.join(self.dir.name, 'out')
        os.makedirs(out)
        args = self.args('unused.txt', tool='tool', data_path=maps, resources_path='data', settings=None,
                         any_maps=False, db=os.path.join(self.dir.name, 'db'), phone='Pixel_7-a3f9', change=15)
        args.output = out
        _, stats, why, _ = nogps_replay.run_day(args, '11-22')
        self.assertIsNone(stats)
        self.assertIn('the log was driven on maps 260714 and --data_path has 250101', why)

    def test_the_text_of_a_day_with_two_boxes_has_both_calibrations_too(self):
        text, _ = self.inputs()
        self.assertEqual([r.split()[2] for r in text if r.startswith('K ')], ['car=AAAA', 'car=BBBB'])
        self.assertEqual(self.text_source, 'log AAAA,BBBB')

    def test_a_restored_car_with_the_way_and_a_lambda_event_are_read(self):
        lines = make_log()
        lines.insert(4, line('18:00:00.210', 'RestoreCarPosition', 'ACTION restore_car ms=@ The car is where it was '
                             'left = 48.4100000,35.0700000,90.0,1,120,15,%d' % (MIDNIGHT + at('17:59:00.000'))))
        lines.insert(5, line('18:00:04.000', 'operator()', 'EVENT gps_signal ms=@ from=GOOD to=COARSE '
                             'GPS signal GOOD -> COARSE'))
        text, db = self.inputs(lines)
        self.assertEqual(text, db)
        (carried,) = [r for r in text if r.startswith('C ')]
        self.assertTrue(carried.endswith(' 120 15'), carried)
        src = nogps_replay.collect_text(*nogps_replay.read([self.path], '11-22'))
        self.assertEqual(len(src.gps_signals), 1)


    def test_the_car_restored_last_in_a_run_is_the_car_of_its_start(self):
        lines = make_log()
        lines.insert(4, line('18:00:00.210', 'RestoreCarPosition', 'ACTION restore_car ms=@ The car is where it was '
                             'left = 48.4100000,35.0700000,90.0,1,%d' % (MIDNIGHT + at('17:59:00.000'))))
        lines.insert(5, line('18:00:30.000', 'RestoreCarPosition', 'ACTION restore_car ms=@ The car is where it was '
                             'left = 48.4200000,35.0800000,95.0,1,%d' % (MIDNIGHT + at('17:59:00.000'))))
        text, db = self.inputs(lines)
        self.assertEqual(text, db)
        (carried,) = [r for r in text if r.startswith('C ')]
        self.assertIn(' 48.4200000 35.0800000 95.0 ', carried)


class ReferenceTest(unittest.TestCase):
    """The mark is measured against GPS on an Android day and against fused= on an iOS day, with the rules of
    nogps_log.py for ref=fused."""

    @staticmethod
    def drive(key, accuracy=5.0, seconds=20, kmh=36.0, course='0'):
        return [dict(ms=ms * 1000, src='INERTIAL', speed='36', age='0.0', pos='48.4%05d,35.07' % (ms * 90),
                     **{key: '48.4%05d,35.07/%s/%s/%s/0.00/3' % (ms * 90, accuracy, kmh, course)})
                for ms in range(1, seconds)]

    def test_android_day_is_measured_against_gps(self):
        track = nogps_replay.GpsTrack(self.drive('gps'))
        self.assertEqual(track.name, 'GPS')
        self.assertIsNotNone(track.at(5000))

    def test_ios_day_is_measured_against_fused(self):
        trips = self.drive('fused')
        track = nogps_replay.GpsTrack(trips)
        self.assertEqual(track.name, 'fused')
        self.assertIsNotNone(track.at(5000))
        stats = nogps_replay.compare_stats(trips, [], trips, [], 0, 86_400_000, 15)
        self.assertEqual(stats['reference'], 'fused')
        self.assertEqual(dict(stats['errors'])['the trip, all']['n'], 18)

    def test_database_rows_carry_markage(self):
        trips = [{('markAge' if k == 'age' else k): v for k, v in t.items()} for t in self.drive('fused')]
        self.assertNotEqual(nogps_replay.GpsTrack(trips).times, [])

    def test_fused_fixes_of_the_error_meter_only(self):
        # Fixes of 100 m, and a fix without a course while the car drives, are not the reference; GPS needs 12 m.
        self.assertEqual(nogps_replay.GpsTrack(self.drive('fused', accuracy=100.0)).times, [])
        self.assertEqual(nogps_replay.GpsTrack(self.drive('fused', course='-')).times, [])
        self.assertNotEqual(nogps_replay.GpsTrack(self.drive('fused', accuracy=20.0)).times, [])
        self.assertEqual(nogps_replay.GpsTrack(self.drive('gps', accuracy=20.0)).times, [])


if __name__ == '__main__':
    unittest.main()
