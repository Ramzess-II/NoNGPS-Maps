#!/usr/bin/env python3
"""Drives a recorded trip of NonGPS Maps again and tells what has changed.

The trip is driven through a navigation of its own by libs/map/nogps_replay, which writes the trip log of that drive,
and <output>.done when it is over. Two programs run it:
- nogps_replay_tool on macOS and Linux, the default: `run` below drives the days with it, a few at a time. Build it
  with optimized C++, ASSERTs kept, in a build folder of its own:
    cmake --preset debug -B build-<name>-o2 -DSKIP_QT_GUI=ON "-DCMAKE_CXX_FLAGS_DEBUG=-O2 -g" \
        "-DCMAKE_C_FLAGS_DEBUG=-O2 -g"
    cmake --build build-<name>-o2 --target nogps_replay_tool
  It takes the .mwm files of one version (pull the phone's: adb pull /sdcard/Android/data/<package>/files/260714)
  and, for what the navigation has learned about the car, settings.ini of the app (of a debug build:
  adb shell run-as <package> cat files/settings.ini > settings.ini). Without it the car is new.
  The car comes from the CALIBRATION line the log wrote before the box data of the file begins: its car, scale,
  tables, factor, lag and accelerometer, with the box id first, so a trip in another car is not driven with the
  values of this one. what that line does not carry is the default, not what settings.ini has, which fills only a day with no such line;
  the car speed unit is never taken from it. `run` tells for each day which of the two the car was driven with.
  The accelerometer of a box is taken only for the box the trip was driven with (the logs tell it): the settings of
  another box give the same replay as without them.
- a debug build of the Android application, on Windows: it drives the file nogps-replay-in.txt put to its folder
  (/sdcard/Android/data/<package>/files/) when it starts, and writes nogps-replay-out.txt. Build it with optimized
  C++ for replays, about 6 times faster, ASSERTs kept:
    ./gradlew assembleFdroidDebug -Parm64 -PnativeOptimized
Compare a change only with a build of the same kind, on the same maps and settings: a few diagnostic values differ
in the last digit.

The logs are the files of the Android and the iOS app, logs/<phone>/<yyyy-MM-dd>/<HHmmss>.log, the tree as the phone writes it
(the names of the earlier versions are not read). A folder given is read with its subfolders: give the whole tree,
a phone or a day. The first line of a file, LOGFMT, tells its phone, and its path does for the OSLog text of iOS;
a file of another layout, or of a format the tools do not know, is skipped with a note and refused when no file is
left. The logs of each phone are driven apart and labeled with the phone, since the lines of two
would be mixed: `days`, `run` and `input` take a tree of several phones, `compare` one phone, as it takes one
replay.
A day is a date of the phone's local time, MM-DD: an iOS line has none, so it is the "Local time:" of its run (UTC)
plus the "Time Zone:" next to it.

  nogps_replay.py input logs --day 10-11 -o nogps-replay-in.txt [--no-taps] [--no-route] [--from HH:MM]
      [--to HH:MM] [--fresh] [--db <databases>]
      makes the file to drive from the trip logs of a day: the rotation, the speed and the acceleration of the
      sensor box, the marks and the buttons of the user, the routes the user asked for. --no-taps leaves only the
      mark each trip starts with, --no-route drives without the routes. Where the application started anew has
      shown the car it kept, or the file begins with the car off the roads, the file gives that kept car instead of
      a tap: a tap would put it on a road. --fresh drives the trip as the first one: the file begins with "D <day>
      fresh", and the speed scale and tables of settings.ini are not taken. Logs of several phones make a file
      each, <name>-<phone>.<ext>.
      --db makes the file from the SQLite databases of `nogps_logs.py import` (<databases>/<phone>-<yyyy-MM-dd>.sqlite)
      instead of the text of the logs, which still tell the day folders (a trip that crosses midnight is in the database of
      the day it began, which the next day reads too): it reads the tables and the keys of the
      lines, not their sentences. The databases are of nogps_db.SCHEMA_VERSION: import the logs again for a new one.
      A time differs from the text one by a millisecond or so: the text has the clock of the line, the database
      the ms= of it. A day of a build that did not tag the box lines is driven without the box, which is told. Where
      the box changes in a day, the file has a K record of each box before its I record (also from the text): a day
      driven in two cars is replayed with the calibration of each.
      --db is the default, the folder db of the tree (logs/<phone>/.. and db/ side by side, where `nogps_logs.py
      import` writes it), also for `compare` and `run`; --text reads the text of the logs as before, for a day with
      no database.

  nogps_replay.py compare logs/<phone> --day 10-11 --replay nogps-replay-out.txt [--db <databases> | --text]
      how far the mark was from GPS on the trip and how far it is driven again, where GPS was seen; on an iOS day the
      reference is fused=, its fixes the ones nogps_log.py measures (ref=fused), and the output says which. The first
      line says which set the day is in. The trip is read from the database; the file driven again is text. The table
      of events then counts what the database has: the rules, events and actions with a name, the route states and the
      seconds of `lost` and `self`. A day driven with a build older than the tags of the lines of the core (a turn not
      at a crossing, a bend that tells nothing, other marks, ...) has no row of them: the table leaves such an event
      out when the database has none, and --text counts them from the plain text.

  nogps_replay.py run logs --tool build-<name>-o2/nogps_replay_tool --data_path <maps> [--settings <ini>]
      [--day MM-DD ...] [-j N] -o <folder> [--no-taps] [--no-route] [--fresh] [--any-maps] [--db <databases>]
      makes the input of every day of the logs, or of the days given, drives them with nogps_replay_tool, N at a time,
      and prints a line of compare a day, the held-out days and the days rules were made from apart, with the
      seconds of all the days of each set. The inputs, the outputs, the log of the tool and the full compare of
      every day are written to the folder <output>/<phone>. A day is not driven when the version of the maps it was
      driven on (the MAPS line of its log) is not the one of --data_path: the roads would differ. --any-maps drives
      it anyway. The inputs, the trips to compare with and the MAPS lines come from the databases, as for input and
      compare. A line tells when the logs come from other builds than the checkout the tool is built from.

  nogps_replay.py days logs
      the days of the logs with the seconds of TRIP lines and the set of each: "held out" (never used to set a rule)
      or "made from". A day is held out when it is a day of LOGFMT 2, HELD_OUT_FROM or later, whose day of the month
      divides by HELD_OUT_DIVISOR, or when it is listed in nogps_held_out_days.txt. The year of a day comes from its
      folder in the tree; a day of a file outside the tree is held out only when listed. A change of how the mark
      moves is replayed on the days of both sets, and the numbers of both go to the PR: better on the days it was
      made from and not on the held-out ones means the rule fits its case only.

The files made here keep the places of the trip: they are not for git. Nothing printed has coordinates.
"""
import argparse
import bisect
import collections
import concurrent.futures
import contextlib
import datetime
import io
import json
import math
import os
import re
import subprocess
import sys
import time

import nogps_db
import nogps_trip_log

MAPS_LINE = re.compile(r'^MAPS (?:ms=\d+ )?version=(\S+)')
LINE = re.compile(r'^(\d\d-\d\d) (\d\d):(\d\d):(\d\d)\.(\d\d\d) \(([^)]*)\) \w/(\w+): (.*)$')
# "I(1) 520.00789 nogps/engine.cpp:2312 LogTrip(): TRIP ...": iOS, seconds since the app started; the "Local time:"
# line of each run (UTC, then its "Time Zone: GMT+2") tells when that was.
IOS_LINE = re.compile(r'^\w\((\d+)\) (\d+\.\d+) (.*)$')
IOS_LOCAL_TIME = re.compile(
    r'Local time: (\d{4}-\d\d-\d\d \d\d:\d\d:\d\d) \+0000(?: , Time Zone: GMT(?:([+-])(\d+)(?::(\d\d))?)?)?')
IOS_CORE_SOURCE = re.compile(r'^\S+\.(?:cpp|hpp):\d+ ')
IOS_TRIP = re.compile(r'^LOGFMT .* trip=(\d\d)(\d\d)(\d\d)')
# A line earlier than the previous one by more than this starts a new run of the app.
IOS_NEW_RUN_MS = 60_000
# The file name matches a zone when its distance from the UTC time is a quarter of an hour this close.
IOS_ZONE_TOLERANCE_S = 120
IOS_STARTED = ' started, detected CPU cores'
FIELD = re.compile(r' (\w+)=(\S+)')
# A lambda is "operator()".
SOURCE = re.compile(r'^\S+:\d+ (\w+(?:\(\))?)\(\): (.*)$')
BOX_INFO = re.compile(r'^Box (?!firmware\b)(\S+) firmware')
# The switches of the user; the core wrote "disabled = " and "enabled = " before 2026-10-29.
GPS_OFF = re.compile(r'^(?:GPS ignored by the user|disabled) = (\d)')
MANUAL = re.compile(r'^(?:Manual mode|enabled) = (\d)')
TAP = re.compile(r'tap = ms::LatLon\((-?[\d.]+), (-?[\d.]+)\) location = ms::LatLon\((-?[\d.]+), (-?[\d.]+)\) '
                 r'bearing = (-?[\d.]+)')
CHECKPOINT = re.compile(r'ms::LatLon\((-?[\d.]+), (-?[\d.]+)\)')
# Since LOGFMT 2 (libs/map/nogps/log_line.hpp) a line of the core begins with a head: the tag, the stable name of a
# rule, an action or an event, "ms=<unix ms>" and the key=value pairs, and the free sentence follows: "RULE
# bend_moved ms=1763800000000 kind=bend Bend: moved along the road by 20 m". The tools still read the sentence, so
# read() takes the head off every line and every pattern here and in nogps_log.py is written for the sentence alone,
# as it was before LOGFMT 2. Reading the name and the keys instead is #464.
HEAD_RE = re.compile(r'^(?:RULE|ACTION|EVENT) \w+ (?:\w+=\S+ )+')
# A data line keeps its tag and has only "ms=" after it: "GYRO ms=1763800000000 12.5 …" is read as "GYRO 12.5 …".
DATA_MS_RE = re.compile(r'^([A-Z][A-Z_\d]*) ms=\d+ ')
SLICE_MS = 200
# A break of the box data longer than this is another trip.
MAX_STAND_FILL_MS = 600_000
SHORT_FILL_MS = 10_000
# Driving TRIP lines farther apart than this have no drive between them.
MAX_DRIVE_TRIP_MS = 7000
# A run of driving in a longer gap is written only when it lasts this long.
MIN_DRIVE_RUN_MS = 5000
# A standing car is written once in this time, Engine::kTripLogStandIntervalMs, with a margin.
STAND_TRIP_MS = 35_000
# The car standing before the first data of the box is driven again for this long at most.
MAX_STAND_BEFORE_MS = 15_000
HELD_OUT_DAYS_FILE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'nogps_held_out_days.txt')
# The held-out rule: from the first day of LOGFMT 2 on, every day of the month that divides by this.
HELD_OUT_FROM = '2026-11-22'
HELD_OUT_DIVISOR = 4
DAY_FOLDER = re.compile(r'(\d{4})-(\d\d-\d\d)$')


def held_out_days(path=HELD_OUT_DAYS_FILE):
    """The days (MM-DD) listed as held out: the lines of the file that are not comments."""
    with open(path, encoding='utf-8') as f:
        return {line.split('#')[0].strip() for line in f} - {''}


def set_of(day, held_out):
    """The set of |day|, yyyy-MM-dd or MM-DD: "held out" by the rule (a yyyy-MM-dd day only) or when |held_out| lists
    it, "made from" otherwise."""
    by_rule = len(day) == 10 and day >= HELD_OUT_FROM and int(day[-2:]) % HELD_OUT_DIVISOR == 0
    return 'held out' if by_rule or day[-5:] in held_out else 'made from'


def dates_of(paths):
    """{MM-DD: yyyy-MM-dd} of the day folders of the logs in the tree, logs/<phone>/<yyyy-MM-dd>/<HHmmss>.log."""
    result = {}
    for path in paths:
        m = DAY_FOLDER.search(os.path.dirname(os.path.abspath(path)))
        if m and nogps_trip_log.tree_path(path):
            result[m.group(2)] = '%s-%s' % m.groups()
    return result


def log_lines(f, zone=None):
    """The lines of a log of either platform as (raw line, MM-DD, ms of the day, tag, body), in the device's local time
    as Android writes it. An iOS line has the tag OMcore when it comes from the C++ core, which is what the Android tag
    marks; a line before the "Local time:" line of its run has no time and is skipped. |zone| is a list of one item, the
    zone in seconds of the last file read of the phone, or None: only the first file of a launch has "Time Zone:", and
    the files that continue it take the zone from it. It is kept up to date here, give the same list for every file."""
    if zone is None:
        zone = [None]
    launch = None  # the local time of the start of the run
    previous = 0
    trip = None  # the local start time of the file, its name "<HHmmss>": the zone of a file that has no "Time Zone:"
    for raw in f:
        line = raw.rstrip('\n')
        m = LINE.match(line)
        if m:
            ms = ((int(m.group(2)) * 60 + int(m.group(3))) * 60 + int(m.group(4))) * 1000 + int(m.group(5))
            yield raw, m.group(1), ms, m.group(7), m.group(8)
            continue
        started = IOS_TRIP.match(line)
        if started:
            trip = (int(started.group(1)) * 60 + int(started.group(2))) * 60 + int(started.group(3))
            continue
        m = IOS_LINE.match(line)
        if not m:
            continue
        seconds, body = round(float(m.group(2)) * 1000), m.group(3)
        # A line is logged late by a few seconds; a new run starts again from 0.
        if seconds + IOS_NEW_RUN_MS < previous:
            launch = None
        previous = seconds
        anchor = IOS_LOCAL_TIME.search(body)
        if anchor:
            utc = datetime.datetime.strptime(anchor.group(1), '%Y-%m-%d %H:%M:%S')
            offset = 0
            if anchor.group(3):
                minutes = int(anchor.group(3)) * 60 + int(anchor.group(4) or 0)
                offset = -minutes * 60 if anchor.group(2) == '-' else minutes * 60
            elif 'Time Zone: GMT' not in body and zone[0] is not None:
                offset = zone[0]
            elif 'Time Zone: GMT' not in body and trip is not None:
                # The first file of a launch has the zone, but not always as "GMT+N" ("EST", "CET"), and no earlier
                # file is known. Its name is local, and it is the time of the file or of the launch it continues:
                # take the zone that either makes a whole quarter of an hour, and none when neither does.
                utc_seconds = (utc.hour * 60 + utc.minute) * 60 + utc.second
                best = None
                for start in (utc_seconds, utc_seconds - seconds // 1000):
                    distance = (trip - start + 12 * 3600) % 86400 - 12 * 3600
                    error = abs(distance - round(distance / 900) * 900)
                    if best is None or error < best[0]:
                        best = (error, round(distance / 900) * 900)
                if best[0] > IOS_ZONE_TOLERANCE_S:
                    launch = None
                    continue
                offset = best[1]
            zone[0] = offset
            launch = utc + datetime.timedelta(seconds=offset, milliseconds=-seconds)
        if launch is None:
            continue
        local = launch + datetime.timedelta(milliseconds=seconds)
        ms = ((local.hour * 60 + local.minute) * 60 + local.second) * 1000 + local.microsecond // 1000
        tag = 'OMcore' if IOS_CORE_SOURCE.match(body) else 'iOS'
        yield raw, local.strftime('%m-%d'), ms, tag, body


def trip_days(paths):
    """The seconds of TRIP lines of every day of the logs."""
    counts = collections.Counter()
    zone = [None]
    for path in paths:
        seen = set()
        with open(path, encoding='utf-8', errors='replace') as f:
            for raw, day, _, tag, body in log_lines(f, zone):
                if tag == 'OMcore' and ' TRIP ' in body and raw not in seen:
                    seen.add(raw)
                    counts[day] += 1
    return counts


def days(args):
    """Every day of the logs of a phone with its seconds of TRIP lines and its set."""
    held_out = held_out_days()
    dates = dates_of(args.logs)
    counts = trip_days(args.logs)
    sets = {day: set_of(dates.get(day, day), held_out) for day in counts}
    for day in sorted(counts):
        print('%s  %6d TRIP lines  %s' % (day, counts[day], sets[day]))
    print('held out %d of %d days' % (list(sets.values()).count('held out'), len(counts)))


def sentence(text):
    """The line without the head of LOGFMT 2, see HEAD_RE: the sentence of a rule, an action or an event, a data
    line with its tag and without its "ms=", and any other line as it is."""
    m = HEAD_RE.match(text)
    if m:
        return text[m.end():]
    return DATA_MS_RE.sub(r'\1 ', text, count=1)


def read(paths, day):
    """The lines of the core of the day: the TRIP lines as dictionaries, the others as (ms of the day, text, the
    function that has written it), and when the application was started."""
    seen = set()
    trips = []
    others = []
    started = []
    zone = [None]
    for path in paths:
        with open(path, encoding='utf-8', errors='replace') as f:
            for raw, line_day, ms, tag, body in log_lines(f, zone):
                if line_day != day or raw in seen:
                    continue
                seen.add(raw)
                if tag != 'OMcore':
                    if 'initNativePlatform()' in body or IOS_STARTED in body:
                        started.append(ms)
                    continue
                source = SOURCE.match(body)
                function, text = (source.group(1), source.group(2)) if source else ('', body)
                text = sentence(text)
                if text.startswith('TRIP '):
                    fields = dict(FIELD.findall(' ' + text))
                    fields['ms'] = ms
                    trips.append(fields)
                else:
                    others.append((ms, text, function))
    trips.sort(key=lambda f: f['ms'])
    others.sort(key=lambda x: x[0])
    return trips, others, sorted(set(started))


def logged_map_versions(others):
    """The map versions (newest first) of each MAPS line of the day's lines, without the lines that have no maps."""
    lines = []
    for _, text, _ in others:
        m = MAPS_LINE.match(text)
        if m and m.group(1) != '-':
            lines.append(m.group(1).split(','))
    return lines


def tool_map_version(data_path):
    """The map version nogps_replay_tool drives on, as it picks it (libs/map/nogps_replay_tool/main.cpp): the newest
    all-digit subfolder of |data_path|, else |data_path| itself when its name is all digits, else None."""
    try:
        names = [n for n in os.listdir(data_path) if n.isdigit() and os.path.isdir(os.path.join(data_path, n))]
    except OSError:
        names = []
    if names:
        return str(max(int(n) for n in names))
    name = os.path.basename(os.path.abspath(data_path))
    return name if name.isdigit() else None


def wrong_maps(args, others):
    """Why the day is not driven on --data_path, or None: its log says the maps of other versions. Only the MAPS
    lines of the --from/--to window and the last one before its start count: what the phone downloaded before was
    replaced, what it downloads later is not driven."""
    if args.any_maps:
        return None
    end = parse_clock(args.end) if args.end else 86_400_000
    begin = parse_clock(args.start) if args.start else 0
    lines = logged_map_versions([o for o in others if o[0] < end])
    before = logged_map_versions([o for o in others if o[0] < begin])
    lines = lines[len(before) - 1:] if before else lines
    if not lines:
        return None
    logged = list(dict.fromkeys(v for line in lines for v in line))
    version = tool_map_version(args.data_path)
    if version is None:
        return ('the version of --data_path is not known (name its folder by the version, as 260714) and the log '
                'has %s: --any-maps drives it anyway' % ','.join(logged))
    # A phone may download newer maps in the middle of the day: every MAPS line has to have the version.
    if any(version not in line for line in lines):
        return 'the log was driven on maps %s and --data_path has %s: --any-maps drives it anyway' % (
            ','.join(logged), version)
    return None


def number(fields, name, default=None):
    value = fields.get(name)
    if value is None:
        return default
    try:
        return float(value.split('/')[0])
    except ValueError:
        return default


def lat_lon(value):
    try:
        lat, lon = value.split('/')[0].split(',')
        return float(lat), float(lon)
    except (ValueError, AttributeError):
        return None


def clock(ms):
    return '%02d:%02d:%02d' % (ms // 3600000, ms // 60000 % 60, ms // 1000 % 60)


def parse_clock(text):
    parts = [int(p) for p in text.split(':')]
    while len(parts) < 3:
        parts.append(0)
    return (parts[0] * 3600 + parts[1] * 60 + parts[2]) * 1000


def slices_of(lines, parse):
    """The parts of the seconds of GYRO or ACCB lines: (the end of the part in ms, its duration, the values)."""
    result = []
    previous_end = None
    for end, values in lines:
        duration = SLICE_MS
        # The box counts the parts by its own samples: they are a bit longer than 200 ms of the phone.
        if previous_end is not None and 900 <= end - previous_end <= 1300:
            duration = (end - previous_end) / len(values)
        previous_end = end
        for i, value in enumerate(values):
            parsed = parse(value)
            if parsed is not None:
                result.append((end - (len(values) - 1 - i) * duration, duration, parsed))
    return result


def moves_by(fields):
    """The core writes a TRIP line every second while the car moves by the box or by GPS, see Engine::LogTrip."""
    if number(fields, 'speed', 0) > 0:
        return True
    for source in ('gps', 'fused'):
        try:
            if float(fields.get(source, '').split('/')[2]) >= 3:
                return True
        except (ValueError, IndexError):
            pass
    return False


# The line of a box the application hears is followed by its CALIBRATION line within this time.
BOX_CALIBRATION_MS = 5000
DAY_MS = 86_400_000
# The values of a CALIBRATION line the replay takes. The unit is left out: the GYRO lines carry the car speed the
# phone has already multiplied by it, a replay that took it would multiply it again.
CALIBRATION_KEYS = ('scale', 'table', 'rough', 'factor', 'lag', 'accel')


def calibration_record(ms, fields):
    """The record "K <ms> car=<id> key=value..." of the CALIBRATION |fields| (the values as the line has them). What
    the fields do not carry is not in the record: the car has not learned it, and the replay takes the default."""
    return 'K %d %s' % (ms, ' '.join(['car=' + fields['car']] + ['%s=%s' % (k, fields[k]) for k in CALIBRATION_KEYS
                                      if k in fields]))


def car_calibration(calibrations, first, data_start):
    """The record of the last of the |calibrations| [(ms, fields)] the log wrote before the box data of the file
    begins (the car still stands then, and the lines after the box connects come in that time), or None. The file
    begins at |first|; a line of the day before it is the state the car was left in."""
    lines = [fields for ms, fields in calibrations if ms <= data_start]
    if not lines or 'car' not in lines[-1]:
        return None
    return calibration_record(first, lines[-1])


def box_calibration(calibrations, box, ms):
    """The fields of the CALIBRATION line the car of |box| has when the box is heard at |ms|: the line written when
    it connects, a moment after, else the last one before."""
    mine = [(c_ms, fields) for c_ms, fields in calibrations if fields.get('car') == box]
    after = [fields for c_ms, fields in mine if 0 <= c_ms - ms <= BOX_CALIBRATION_MS]
    before = [fields for c_ms, fields in mine if c_ms < ms]
    return after[0] if after else before[-1] if before else None


class Source:
    """What the input of a day is made from, whether the logs or the database have it: the TRIP lines as dictionaries
    of the fields the input takes (the text of the log, with the time as ms of the day), and
    - started: when the application was started;
    - actions: what the application and the user did, [(ms, order at the same time, the record, done by the user)];
    - routes: [(ms, the points the user asked a route through or None, the route is followed or closed)];
    - restores: where the application started anew has found the car it kept, [(ms, the kept car as it was written)];
    - gyro_lines: [(ms, [(rotation of the part, the speed of the car, what the lost lines had) for 5 parts])];
    - accel_lines: [(ms, [(h1, h2, up, jolt) of 5 parts as numbers])];
    - gps_signals: when the state of GPS changed;
    - boxes: [(ms, box id)] heard;
    - gps_switches: when the user switched GPS off or on, [(ms, 'set', switched off)]; the text log has more:
      (ms, 'other', None) for a line of the switch that tells nothing and (ms, 'ignoring', None) for GPS that was
      ignored while it was off;
    - calibrations: [(ms, the key=value of a CALIBRATION line)];
    - others: [(ms, sentence, '')] of the rows of the database that read() gives as the others, for the compare."""

    def __init__(self, trips):
        self.trips = trips
        self.started = []
        self.actions = []
        self.routes = []
        self.restores = []
        self.gyro_lines = []
        self.accel_lines = []
        self.gps_signals = []
        self.boxes = []
        self.gps_switches = []
        self.calibrations = []
        self.others = []
        self.total_before = None
        self.notes = []

    def add_gyro(self, ms, total, deltas, speeds):
        """A GYRO line: the total rotation since the start and the rotation and the speed of its 5 parts."""
        if len(deltas) != 5 or len(speeds) != 5:
            return
        # The parts are rounded to 0.01 degrees and the total is not: what the rounding has lost in a second
        # is given back, so the heading doesn't drift over an hour.
        if self.gyro_lines and 900 <= ms - self.gyro_lines[-1][0] <= 1300 and self.total_before is not None:
            lost = total - self.total_before - sum(deltas)
            if abs(lost) <= 0.2:
                deltas = [d + lost / 5 for d in deltas]
        # What the car has rotated since the previous line, if a line between them is lost.
        between = total - sum(deltas) - self.total_before if self.total_before is not None else 0
        self.total_before = total
        self.gyro_lines.append((ms, [(d, v, between if i == 0 else 0) for i, (d, v) in enumerate(zip(deltas, speeds))]))


def accel_value(text):
    try:
        h1, h2, up, jolt = [float(v) for v in text.split(',')]
    except ValueError:
        return None
    return round(h1 * 1000), round(h2 * 1000), round(up * 1000), round(jolt * 1000)


def collect_text(trips, others, started):
    """The Source of the lines read() has given."""
    src = Source(trips)
    src.started = started
    actions = src.actions
    actions.extend((ms, 0, 'S %d 2' % ms, False) for ms in started)
    accel_lines = src.accel_lines
    by_itself_ms = None
    routes = src.routes
    asked_ms = None
    restores = src.restores
    for ms, text, function in others:
        if text.startswith('GYRO '):
            parts = text.split()
            src.add_gyro(ms, float(parts[1]), [float(p) for p in parts[2:7]], [int(p) for p in parts[7:12]])
        elif text.startswith('ACCB_BEFORE '):
            parts = text.split()
            accel_lines.append((ms - int(parts[1]) * 1000, [accel_value(v) for v in parts[2:7]]))
        elif text.startswith('ACCB '):
            accel_lines.append((ms, [accel_value(v) for v in text.split()[1:6]]))
        elif function == 'Start' and text == 'Start':
            actions.append((ms, 1, 'S %d 1' % ms, False))
        elif function == 'Stop' and text == 'Stop':
            actions.append((ms, 1, 'S %d 0' % ms, False))
        elif function == 'OnBleState' and text.startswith('Bluetooth = '):
            # The connection that probes a pairing thought lost is no link: the flag is written since #474, and the
            # logs of the trips driven before it have no field for it.
            lost = '1' if text.endswith('bond lost = 1') else '0'
            actions.append((ms, 2, 'L %d %s %s' % (ms, text.split()[2], lost), False))
        elif function == 'OnInfo' and BOX_INFO.match(text):
            actions.append((ms, 2, 'I %d %s' % (ms, BOX_INFO.match(text).group(1)), False))
            src.boxes.append((ms, BOX_INFO.match(text).group(1)))
        elif function == 'SetGpsDisabled' and GPS_OFF.match(text):
            actions.append((ms, 3, 'X %d %s' % (ms, GPS_OFF.match(text).group(1)), False))
            src.gps_switches.append((ms, 'set', GPS_OFF.match(text).group(1) == '1'))
        elif function == 'SetGpsDisabled':
            src.gps_switches.append((ms, 'other', None))
        elif text.startswith('GPS is disabled, ignoring'):
            src.gps_switches.append((ms, 'ignoring', None))
        elif text.startswith('Entering the manual mode') or text.startswith('GPS is trusted again'):
            by_itself_ms = ms
        elif function == 'SetManualMode' and MANUAL.match(text):
            # The navigation turns the manual mode on and off by itself too, and does it again here.
            if by_itself_ms is None or ms - by_itself_ms > 5:
                actions.append((ms, 3, 'A %d %s' % (ms, MANUAL.match(text).group(1)), False))
        elif text.startswith('tap = '):
            m = TAP.search(text)
            if m:
                actions.append((ms, 6, 'T %d %s %s' % (ms, m.group(1), m.group(2)), True))
                actions.append((ms, 6, 'H %d %s' % (ms, m.group(5)), True))
        elif function == 'RestoreCarPosition' and text.startswith('The car is where it was left = '):
            restores.append((ms, text.split(' = ', 1)[1].split(',')))
        elif text.startswith('Reversed the car'):
            actions.append((ms, 6, 'R %d' % ms, True))
        elif function == 'SwitchMark' and text == 'Switching the mark':
            actions.append((ms, 6, 'W %d' % ms, True))
        elif text.startswith('Moved the position by'):
            m = re.match(r'Moved the position by (-?[\d.]+)', text)
            if m:
                actions.append((ms, 6, 'M %d %s' % (ms, m.group(1)), True))
        elif text.startswith('paused = '):
            actions.append((ms, 6, 'P %d %s' % (ms, text.split()[2]), True))
        elif function == 'SetState' and text.startswith('Routing session state: '):
            # A route the user asks for is built, a route the car has left is rebuilt: the latter is done again by
            # the route of the trip driven again.
            state = text.split()[-1]
            if state == 'RouteBuilding':
                asked_ms = ms
            elif state == 'NoValidRoute':
                routes.append((ms, None, False))
        elif function == 'CalculateRoute' and text.startswith('Calculating the route') and asked_ms is not None:
            points = CHECKPOINT.findall(text.split('startDirection')[0])
            if len(points) >= 2 and ms - asked_ms <= 5000:
                routes.append((asked_ms, points, False))
            asked_ms = None
        elif function == 'EnableFollowMode' and text.split()[-1] in ('OnRoute', 'RouteNotStarted'):
            routes.append((ms, None, True))
    # What the log tells about GPS and the car, besides the actions above.
    for ms, text, function in others:
        if text.startswith('GPS signal '):
            src.gps_signals.append(ms)
        elif text.startswith('CALIBRATION '):
            src.calibrations.append((ms, dict(FIELD.findall(' ' + text))))
    return src


def make_input(args):
    trips, others, started = read(args.logs, args.day)
    build_input(args, collect_text(trips, others, started))


def build_input(args, src):
    """Writes the input file of args.day, args.output, made from the Source |src|."""
    trips, started, actions, routes, restores = src.trips, src.started, src.actions, src.routes, src.restores
    gyro_lines, accel_lines = src.gyro_lines, src.accel_lines
    start = parse_clock(args.start) if args.start else 0
    end = parse_clock(args.end) if args.end else 86_400_000
    if args.no_route:
        routes = []
    for ms, points, follow in routes:
        if points:
            actions.append((ms, 7, 'N %d %s' % (ms, ' '.join('%s %s' % p for p in points)), False))
        else:
            actions.append((ms, 7, 'F %d %d' % (ms, follow), False))

    # GPS as the application has seen it, a position a second. What it has told to be spoofed is left out: it is
    # told so by the network positions, which are not driven again.
    def optional(text, scale):
        try:
            return '%.2f' % (float(text) * scale)
        except ValueError:
            return '-'

    fix_ms = None
    # The last GPS position given and the number of the TRIP line it is from.
    last_fix = None
    # GPS changed or the application started anew while the car stood: GPS did not go on as it was.
    breaks = sorted(src.gps_signals + started)
    for k, f in enumerate(trips):
        value = f.get('gps')
        if not value or f.get('spoofed') == '1':
            continue
        parts = value.split('/')
        position = lat_lon(value)
        try:
            accuracy = float(parts[1])
            age = float(parts[4])
        except (ValueError, IndexError):
            continue
        at = f['ms'] - age * 1000
        if position is None or age > 1.05 or (fix_ms is not None and at - fix_ms < 300):
            continue
        fix_ms = at
        # The accuracy of the bearing tells if a slow car takes its heading from GPS. Older logs don't have it:
        # the car looking where GPS did has taken it.
        if len(parts) > 5:
            bearing_accuracy = optional(parts[5], 1)
        else:
            bearing_accuracy = '-'
            try:
                took = abs((float(parts[3]) - number(f, 'hdg', 1e9) + 180) % 360 - 180) <= 6
                if took and f.get('hdg', '').endswith('/GPS'):
                    bearing_accuracy = '5.00'
            except ValueError:
                pass
        rest = '%.6f %.6f %.1f %s %s %s' % (position[0], position[1], accuracy, optional(parts[2], 1 / 3.6),
                                           optional(parts[3], 1), bearing_accuracy)
        # A standing car is written once in STAND_TRIP_MS: GPS has given the same position every second meanwhile,
        # a pause would be GPS lost.
        if (last_fix and last_fix[1] == k - 1 and 1500 < f['ms'] - trips[k - 1]['ms'] <= STAND_TRIP_MS and
                not moves_by(trips[k - 1]) and
                bisect.bisect_right(breaks, trips[k - 1]['ms']) == bisect.bisect_left(breaks, f['ms'])):
            fill = last_fix[0] + 1000
            while fill < at - 500:
                actions.append((fill, 4, 'G %d %s' % (round(fill), last_fix[2]), False))
                fill += 1000
        last_fix = (at, k, rest)
        actions.append((at, 4, 'G %d %s' % (round(at), rest), False))
    accel_lines.sort(key=lambda x: x[0])

    gyro = slices_of(gyro_lines, lambda v: v)
    accel = slices_of(accel_lines, lambda v: v)
    accel_times = [a[0] for a in accel]
    trip_times = [f['ms'] for f in trips]
    # The car kept is given with the start it belongs to, as old as the first trip line after it tells. Where the
    # engine restores it again later, when a box is heard or its car values are read, the last one of the run is the
    # car the trip started from: the replay takes one car at the start.
    carried = {}
    for ms, kept in restores:
        opened = max((s for s in started if s <= ms), default=None)
        # Saved with the way since the known place and its accuracy, or without them.
        if opened is None or len(kept) not in (5, 7):
            continue
        i = bisect.bisect_left(trip_times, ms)
        age = next((number(f, 'markAge') * 1000 - (f['ms'] - ms) for f in trips[i:i + 5] if 'markAge' in f), 0)
        way = ' %s %s' % (kept[4], kept[5]) if len(kept) == 7 else ''
        # The car is as old as it was at the start, not at the restore.
        carried[opened] = 'C %d %s %s %s %s %d%s' % (opened, kept[0], kept[1], kept[2], kept[3],
                                                     max(0, age - (ms - opened)), way)
    for opened, row in carried.items():
        actions.append((opened, 0, row, False))

    def accel_at(ms, window):
        i = bisect.bisect_left(accel_times, ms)
        best = None
        for j in (i - 1, i):
            if 0 <= j < len(accel) and (best is None or abs(accel[j][0] - ms) < abs(best[0] - ms)):
                best = accel[j]
        return best[2] if best and abs(best[0] - ms) <= window else None

    def accel_field(ms):
        """The acceleration of the part nearest in 3 s. Its jolt only if the part is of this time: a part taken for
        other times too would drive one hit of a pothole again."""
        a = accel_at(ms, 3000)
        if not a:
            return '-'
        return '%d %d %d %d' % (a[:3] + (a[3] if accel_at(ms, 150) else 0,))

    def flags_at(ms):
        i = bisect.bisect_right(trip_times, ms) - 1
        return trips[i].get('bf', '17') if i >= 0 else '17'

    def stands(from_ms, to_ms):
        """The application was running and the box was heard all the time: the car stood, a second it moves or
        rotates in is written. A standing car has a TRIP line once in STAND_TRIP_MS, every second in older logs."""
        rows = trips[bisect.bisect_left(trip_times, from_ms):bisect.bisect_right(trip_times, to_ms)]
        times = [from_ms] + [f['ms'] for f in rows] + [to_ms]
        return ((rows or to_ms - from_ms <= 1250) and all(b - a <= STAND_TRIP_MS for a, b in zip(times, times[1:])) and
                all(number(f, 'speed', -1) >= 0 and f.get('src') != 'GPS' for f in rows))

    def speed_at(ms):
        """The speed of the nearest trip line. A second of the box is not written when the car reports 0 at its end:
        the faster of the lines around drove on a car that stood, on October 18 at 21:23:30 a stand of 1.5 s was
        driven again as 0.4 s."""
        i = bisect.bisect_right(trip_times, ms)
        rows = [f for f in trips[max(0, i - 1):i + 1] if abs(f['ms'] - ms) <= 1500]
        nearest = min(rows, key=lambda f: abs(f['ms'] - ms), default=None)
        return int(number(nearest, 'speed', 0)) if nearest else None

    records = []  # (ms, order at the same time, text)
    previous = None
    for at, duration, (delta, speed, between) in gyro:
        if not (start <= at <= end):
            continue
        gap = at - duration - previous if previous is not None else None
        if gap is None or gap > MAX_STAND_FILL_MS or (gap > 2 * SLICE_MS and not stands(previous, at - duration)):
            # Nothing has come from the box meanwhile. Then the car stood for some seconds before it moved: a
            # standing car is not written, but how long it stood tells which way it starts.
            begin = at - duration
            i = bisect.bisect_right(trip_times, begin) - 1
            while (i >= 0 and begin - trips[i]['ms'] <= MAX_STAND_BEFORE_MS and trips[i].get('speed') == '0' and
                   (previous is None or trips[i]['ms'] > previous)):
                i -= 1
            stood_from = trips[i + 1]['ms'] if i + 1 < len(trips) and trips[i + 1]['ms'] < begin else begin
            # A standing car is written seldom: it has stood since a line of 0 km/h before.
            if (i >= 0 and trips[i].get('speed') == '0' and 1500 < stood_from - trips[i]['ms'] <= STAND_TRIP_MS and
                    (previous is None or trips[i]['ms'] > previous)):
                stood_from = min(stood_from, max(trips[i]['ms'], begin - MAX_STAND_BEFORE_MS))
            records.append((stood_from, 5, 'J %d' % round(stood_from)))
            count = round((begin - stood_from) / SLICE_MS)
            for k in range(count):
                t = stood_from + (begin - stood_from) * (k + 1) / count
                records.append((t, 5, 'B %d %d 0 0 %s %s' % (round(t), round((begin - stood_from) / count),
                                                             flags_at(t), accel_field(t))))
        elif gap > SLICE_MS / 2:
            # Nothing is written about the box while the car stands. A second of a driving car is lost from the
            # log now and then, on iOS for 20 s on a straight road: the car has driven on with the speed of the trip
            # line of that second, and has rotated as much as the total rotation tells.
            count = max(1, round(gap / SLICE_MS))
            times = [previous + gap * (i + 1) / count for i in range(count)]
            known = [speed_at(t) for t in times]
            speeds = [v or 0 for v in known]
            short = gap <= SHORT_FILL_MS
            if not short:
                # TRIP lines can be farther apart than a second: seconds between two driving lines are driving.
                heard = [k for k, v in enumerate(known) if v is not None]
                for a, b in zip(heard, heard[1:]):
                    if speeds[a] > 0 and speeds[b] > 0 and times[b] - times[a] <= MAX_DRIVE_TRIP_MS:
                        speeds[a + 1:b] = [speeds[a]] * (b - a - 1)
                # A longer gap drives only the runs of seconds that are driving for long enough: a stray second of
                # 1 km/h at the edge of a stop is not, a drive before or after a stop is.
                k = 0
                while k < count:
                    end_run = k
                    while end_run < count and (speeds[end_run] > 0) == (speeds[k] > 0):
                        end_run += 1
                    if speeds[k] > 0 and (end_run - k) * gap / count < MIN_DRIVE_RUN_MS:
                        speeds[k:end_run] = [0] * (end_run - k)
                    k = end_run
            driving = sum(v > 0 for v in speeds)
            for t, v in zip(times, speeds):
                turn = round(between * 1000 / (count if short else driving)) if short and driving or v > 0 else 0
                records.append((t, 5, 'B %d %d %d %d %s %s' % (
                    round(t), round(gap / count), turn, v, flags_at(t), accel_field(t))))
        records.append((at, 5, 'B %d %d %d %d %s %s' % (round(at), round(duration), round(delta * 1000), speed,
                                                        flags_at(at), accel_field(at))))
        previous = at
    if not records:
        print('no box data in the logs of', args.day)
        return
    first = round(records[0][0]) - 1000
    # The file begins when the application was started before that, if it was that day: with all it was given since.
    if any(start <= ms <= first for ms in started):
        first = max(ms for ms in started if start <= ms <= first)

    # The box data only: the start of the application of the file is not counted in.
    data_start = min(r[0] for r in records)
    for ms, order, text, by_user in actions:
        if first <= ms <= end and not (by_user and args.no_taps):
            records.append((ms, order, text))

    calibration = car_calibration(src.calibrations, first, data_start)
    if calibration:
        # Before the start of the application: the engine reads it from the storage when it is made.
        records.append((first, -5, calibration))
    cars = [calibration.split()[2][len('car='):]] if calibration else []
    # What the navigation was like when the file begins, unless the application is started right then.
    if not any(first <= ms <= first + 10_000 for ms in started):
        i = min(bisect.bisect_left(trip_times, first), len(trips) - 1)
        state = trips[i] if trips else {}
        position = lat_lon(state.get('pos'))
        heading = number(state, 'hdg')
        # A tap would put the car standing off the roads on a road, looking along it: on October 19 and 23 it stood
        # across its road in the yard, and the trip driven again went the other way. It is started as the
        # application keeps it then.
        kept = state.get('src') in ('MANUAL', 'INERTIAL') and position and state.get('road') == '0'
        records.append((first, -4, 'S %d 2' % first))
        if kept:
            records.append((first, -4, 'C %d %.6f %.6f %s 1 %d' % (
                first, position[0], position[1], '-' if heading is None else '%.1f' % heading,
                round(number(state, 'markAge', 0) * 1000))))
        records.append((first, -3, 'S %d 1' % first))
        if state.get('link', '').endswith('/CONNECTED'):
            # The trip line tells the state and not the flag: it is the one of the last state written before.
            lost = [r[2].split()[-1] for r in actions if r[2].startswith('L ') and r[0] <= first]
            records.append((first, -3, 'L %d CONNECTED %s' % (first, lost[-1] if lost else '0')))
            # The box the application has heard before the file begins.
            box = [id_ for ms, id_ in src.boxes if ms <= first]
            if box:
                records.append((first, -3, 'I %d %s' % (first, box[-1])))
        # GPS switched off stays so: since the choice is kept after a restart too. On October 19 it was switched off
        # the day before, and the first GPS position came minutes after the file begins.
        disabled = None
        for ms, kind, switched in sorted(src.gps_switches, key=lambda s: s[0]):
            if kind == 'set' and ms <= first:
                disabled = switched
            elif kind == 'ignoring' and (ms < first or disabled is None):
                # The database dates the note by the line before it, which can be before the file begins.
                disabled = True
            elif disabled is None and ms >= first and kind in ('set', 'other'):
                break
        if disabled:
            records.append((first, -2, 'X %d 1' % first))
        if state.get('src') in ('MANUAL', 'INERTIAL') and position and not kept:
            records.append((first, -1, 'A %d 1' % first))
            records.append((first, -1, 'T %d %.6f %.6f' % (first, position[0], position[1])))
            if heading is not None:
                records.append((first, -1, 'H %d %.0f' % (first, heading)))
        # The route the car follows when the file begins is asked for from where the car is.
        asked = None
        followed = False
        for ms, points, follow in routes:
            if ms >= first:
                break
            if points:
                asked, followed = points, False
            elif follow:
                followed = asked is not None
            else:
                asked = None
        if asked and position:
            there = ' '.join('%s %s' % p for p in asked[1:])
            records.append((first, 0, 'N %d %.6f %.6f %s' % (first, position[0], position[1], there)))
            if followed:
                records.append((first, 1, 'F %d 1' % first))

    # A day driven with two boxes: the car of each box learned its own values, they are taken before its I record.
    for ms, order, text in sorted((r for r in records if r[2].startswith('I ')), key=lambda r: (r[0], r[1])):
        box = text.split()[2]
        if cars and box != cars[-1]:
            fields = box_calibration(src.calibrations, box, ms)
            if fields:
                records.append((ms, order - 0.5, calibration_record(ms, fields)))
                cars.append(box)
        elif not cars:
            cars.append(box)
    with_log = [r[2].split()[2][len('car='):] for r in records if r[2].startswith('K ')]
    args.calibration_source = 'log %s' % ','.join(dict.fromkeys(with_log)) if with_log else 'settings'

    records.sort(key=lambda r: (r[0], r[1]))
    with open(args.output, 'w', encoding='ascii', newline='\n') as f:
        f.write('D %s%s\n' % (args.day, ' fresh' if getattr(args, 'fresh', False) else ''))
        for _, _, text in records:
            f.write(text + '\n')
    kinds = collections.Counter(r[2][0] for r in records)
    print('written %s: %.1f h of the box in %d pieces, GPS %d, taps %d, reverse %d, pause %d, moved %d, '
          'GPS switched %d, manual mode %d, starts %d, routes asked for %d' % (
              args.output, kinds['B'] * SLICE_MS / 3.6e6, kinds['J'], kinds['G'], kinds['T'], kinds['R'], kinds['P'],
              kinds['M'], kinds['X'], kinds['A'], kinds['S'], kinds['N']))


def fix_text(fix):
    """The "lat,lon/accuracy/km/h/course/age/accuracy of the course" of a fix row, as the log writes it."""
    def value(v):
        return '-' if v is None else repr(v)
    return '%r,%r/%s/%s/%s/%s/%s' % (fix['lat'], fix['lon'], value(fix['acc_m']), value(fix['kmh']),
                                     value(fix['bearing']), value(fix['age_s']), value(fix['bearing_acc_deg']))


def collect_db(paths, day):
    """The Source of the day |day| (MM-DD) of the databases |paths| of phone-days (nogps_db.py), the one of the day
    folder and the one of the day before it: a trip that crosses midnight is in the folder of the day it began.
    The tables and the keys of the lines, no sentence but the ones of ble_state, box_info and restore_car, which
    have no keys. The time of a row is UTC; the day and the ms of the day are the phone's local ones, by the offset
    its logs tell. The rows of a line that two files of the day have both are one."""
    src = Source([])
    offsets = [db_offset(path) for path in paths]
    known = next((o for o in offsets if o is not None), None)
    if known is None:
        raise ValueError('no file of the days %s tells the local time of the phone' % ', '.join(paths))
    for path, offset in zip(paths, offsets):
        add_db(src, path, day, known if offset is None else offset)
    return src


def db_offset(path):
    """The offset of the phone's local time from UTC by the logs of the database |path|, None when none tells it: a
    day folder that only holds the after-midnight part of a trip has no log named by its start."""
    conn = nogps_db.open_db(path)
    with contextlib.closing(conn):
        return nogps_db.utc_offset_ms(conn.execute('SELECT MIN(day) FROM file').fetchone()[0],
                                      [(r['name'], r['header_ms']) for r in conn.execute(
                                          'SELECT name, header_ms FROM file')])


def add_db(src, path, day, offset):
    """The rows of the day |day| of the database |path| into |src|, by the phone's UTC |offset| in ms."""
    conn = nogps_db.open_db(path)
    with contextlib.closing(conn):
        date = conn.execute('SELECT MIN(day) FROM file').fetchone()[0]
        if date is not None and date[5:] != day:
            date = (datetime.date.fromisoformat(date) + datetime.timedelta(days=1)).isoformat()
        if date is None or date[5:] != day:
            raise ValueError('%s is not of the day %s' % (path, day))
        midnight = nogps_db.local_ms(date, '000000') - offset

        def local(ms):
            return ms - midnight if 0 <= ms - midnight < DAY_MS else None

        fixes = {(r['ms'], r['kind']): r for r in conn.execute(
            'SELECT DISTINCT ms, kind, lat, lon, acc_m, kmh, bearing, bearing_acc_deg, age_s FROM fix')}
        trips = src.trips
        for r in conn.execute('SELECT DISTINCT ms, src, lat, lon, speed_kmh, mark_age_s, hdg, hdg_src, spoofed, road, '
                              'link, box_flags, lost, self_off FROM sample ORDER BY ms'):
            ms = local(r['ms'])
            if ms is None:
                continue
            fields = {'ms': ms, 'src': r['src']}
            if r['box_flags'] is not None:
                fields['bf'] = '%X' % r['box_flags']
            for key, column in (('speed', 'speed_kmh'), ('spoofed', 'spoofed'), ('road', 'road'), ('link', 'link'),
                                ('lost', 'lost'), ('self', 'self_off')):
                if r[column] is not None:
                    fields[key] = str(r[column])
            if r['lat'] is not None:
                fields['pos'] = '%r,%r' % (r['lat'], r['lon'])
            if r['mark_age_s'] is not None:
                fields['markAge'] = repr(r['mark_age_s'])
            if r['hdg_src'] is not None:
                fields['hdg'] = '%s/%s' % ('-' if r['hdg'] is None else repr(r['hdg']), r['hdg_src'])
            for kind in ('gps', 'fused'):
                if (r['ms'], kind) in fixes:
                    fields[kind] = fix_text(fixes[r['ms'], kind])
            trips.append(fields)

        sensors = collections.defaultdict(dict)
        for r in conn.execute("SELECT DISTINCT kind, ms, slice, v1, v2, v3, v4 FROM sensor "
                              "WHERE kind IN ('gyro', 'accb') ORDER BY ms, slice"):
            if local(r['ms']) is not None:
                sensors[r['kind'], local(r['ms'])][r['slice']] = r
        for (kind, ms), parts in sorted(sensors.items(), key=lambda item: item[0][1]):
            rows = [parts[i] for i in range(5) if i in parts]
            if len(rows) != 5:
                continue
            if kind == 'gyro':
                src.add_gyro(ms, rows[0]['v3'], [r['v1'] for r in rows], [int(r['v2']) for r in rows])
            else:
                src.accel_lines.append((ms, [tuple(round(r[v] * 1000) for v in ('v1', 'v2', 'v3', 'v4'))
                                             for r in rows]))

        followed = False
        for r in conn.execute('SELECT DISTINCT ms, kind, payload, text FROM action ORDER BY ms'):
            ms = local(r['ms'])
            if ms is None:
                continue
            keys = json.loads(r['payload'])
            kind, text = r['kind'], r['text']
            if kind == 'start':
                if keys.get('launch'):
                    began = local(int(keys['launch']))
                    began = ms if began is None else began
                    src.started.append(began)
                    src.actions.append((began, 0, 'S %d 2' % began, False))
                src.actions.append((ms, 1, 'S %d 1' % ms, False))
            elif kind == 'stop':
                src.actions.append((ms, 1, 'S %d 0' % ms, False))
            elif kind == 'ble_state':
                lost = '1' if text.endswith('bond lost = 1') else '0'
                src.actions.append((ms, 2, 'L %d %s %s' % (ms, text.split()[2], lost), False))
            elif kind == 'box_info':
                src.actions.append((ms, 2, 'I %d %s' % (ms, BOX_INFO.match(text).group(1)), False))
                src.boxes.append((ms, BOX_INFO.match(text).group(1)))
            elif kind == 'gps_off':
                src.actions.append((ms, 3, 'X %d %s' % (ms, keys['disabled']), False))
                src.gps_switches.append((ms, 'set', keys['disabled'] == '1'))
            elif kind == 'manual':
                # The navigation turns the manual mode on and off by itself too, and does it again here.
                if keys['by'] not in ('core', 'gps_back'):
                    src.actions.append((ms, 3, 'A %d %s' % (ms, keys['enabled']), False))
            elif kind == 'tap':
                src.actions.append((ms, 6, 'T %d %s %s' % (ms, keys['tap_lat'], keys['tap_lon']), True))
                src.actions.append((ms, 6, 'H %d %s' % (ms, keys['bearing']), True))
            elif kind == 'restore_car':
                src.restores.append((ms, text.split(' = ', 1)[1].split(',')))
            elif kind == 'reverse':
                src.actions.append((ms, 6, 'R %d' % ms, True))
            elif kind == 'switch_mark':
                src.actions.append((ms, 6, 'W %d' % ms, True))
            elif kind == 'shift':
                src.actions.append((ms, 6, 'M %d %s' % (ms, keys['m']), True))
            elif kind == 'route':
                # A route the user asks for is built, a route the car has left is rebuilt: the latter is done again by
                # the route of the trip driven again.
                state = text.split()[3]
                if state == 'RouteBuilding':
                    followed = False
                    if 'points' in keys:
                        src.routes.append((ms, [tuple(p.split(',')) for p in keys['points'].split(';')], False))
                elif state == 'NoValidRoute':
                    src.routes.append((ms, None, False))
            elif kind == 'route_follow' and not followed and text.endswith(' was RouteNotStarted'):
                # The user starts to follow the route; the rebuilt one is followed again by itself.
                followed = True
                src.routes.append((ms, None, True))

        for table, column in (('rule', 'name'), ('event', 'name'), ('action', 'kind')):
            src.others += [(local(r['ms']), r['text'], '') for r in conn.execute(
                'SELECT DISTINCT ms, text FROM %s' % table) if local(r['ms']) is not None]
        src.gps_switches += [(local(r['ms']), 'ignoring', None) for r in conn.execute(
            "SELECT DISTINCT ms FROM note WHERE tag = 'GPS_IGNORED'") if local(r['ms']) is not None]
        src.others += [(local(r['ms']), 'MAPS ' + r['text'], '') for r in conn.execute(
            "SELECT DISTINCT ms, text FROM note WHERE tag = 'MAPS'") if local(r['ms']) is not None]

        links = conn.execute("SELECT COUNT(*) FROM sample WHERE link LIKE '%/CONNECTED'").fetchone()[0]
        if links and not conn.execute("SELECT COUNT(*) FROM action WHERE kind = 'ble_state'").fetchone()[0]:
            src.notes.append('%s has a box connected and no ble_state: the build of the log did not tag the box lines, '
                             'the day is driven without the box' % path)
        src.gps_signals += [local(r['ms']) for r in conn.execute(
            "SELECT DISTINCT ms FROM event WHERE name = 'gps_signal' ORDER BY ms") if local(r['ms']) is not None]
        for r in conn.execute('SELECT DISTINCT ms, car, scale, tbl, rough, factor, lag, accel FROM calibration '
                              'ORDER BY ms'):
            if local(r['ms']) is None:
                continue
            fields = {'car': r['car'] or '-'}
            for key, column in (('scale', 'scale'), ('table', 'tbl'), ('rough', 'rough'), ('factor', 'factor'),
                                ('lag', 'lag'), ('accel', 'accel')):
                if r[column] is not None:
                    fields[key] = str(r[column])
            src.calibrations.append((local(r['ms']), fields))


def db_of(folder, phone, logs, day):
    """The databases of |day| (MM-DD) of |phone| in |folder|, as `nogps_logs.py import` writes them, the one of the day
    before first: the day folder of the logs tells the date, and a trip that crosses midnight is in the folder of the
    day it began. A day that only has the end of such a trip has no folder of its own."""
    dates = dates_of(logs)
    date = dates.get(day)
    if date:
        before = (datetime.date.fromisoformat(date) - datetime.timedelta(days=1)).isoformat()
        wanted = [before, date]
    else:
        wanted = [d for d in dates.values()
                  if (datetime.date.fromisoformat(d) + datetime.timedelta(days=1)).strftime('%m-%d') == day]
    paths = [os.path.join(folder, nogps_db.db_name(phone, d)) for d in wanted]
    paths = [p for p in paths if os.path.isfile(p) or p == paths[-1] and date]
    if not paths:
        raise ValueError('the day %s is not in a day folder of the logs, the database has no name' % day)
    return paths


def read_db(args, day):
    """read() from the databases of args.db: the trips and the others of the day |day|, and the notes to tell."""
    src = collect_db(db_of(args.db, args.phone, args.logs, day), day)
    return sorted(src.trips, key=lambda f: f['ms']), sorted(src.others, key=lambda x: x[0]), src.notes


def default_db(paths):
    """The folder db of the tree the logs |paths| are in, logs/<phone>/<yyyy-MM-dd>/<HHmmss>.log: the one
    `nogps_logs.py import` writes beside <phone>, None when the tree has none."""
    for path in paths:
        folder = os.path.join(os.path.dirname(os.path.abspath(path)), '..', '..', 'db')
        if os.path.isdir(folder):
            return os.path.normpath(folder)
    return None


def make_input_db(args, paths):
    """make_input() from the databases |paths| of the phone-days instead of the text logs."""
    src = collect_db([paths] if isinstance(paths, str) else paths, args.day)
    for note in src.notes:
        print('note:', note, file=sys.stderr)
    build_input(args, src)


def meters(a, b):
    north = (a[0] - b[0]) * 111320.0
    east = (a[1] - b[1]) * 111320.0 * math.cos(math.radians(a[0]))
    return math.hypot(north, east)


class GpsTrack:
    """The reference of the trip, to tell where the car was at any moment: the GPS of an Android trip, else the fused
    position of an iOS trip, the fixes nogps_log.py measures against with ref=fused (nogps_trip_log.ErrorMeter)."""

    def __init__(self, trips):
        points = {}
        self.name = 'GPS'
        if not any('gps' in f for f in trips) and any('fused' in f for f in trips):
            self.name = 'fused'
            self.add_fused(points, trips)
        else:
            self.add_gps(points, trips)
        self.times = sorted(points)
        self.points = [points[t] for t in self.times]

    @staticmethod
    def add_gps(points, trips):
        for f in trips:
            value = f.get('gps')
            if not value or f.get('spoofed') == '1':
                continue
            parts = value.split('/')
            position = lat_lon(value)
            try:
                accuracy = float(parts[1])
                age = float(parts[4])
            except (ValueError, IndexError):
                continue
            if position is None or accuracy > 12 or age > 2.5:
                continue
            points[round(f['ms'] - age * 1000)] = position

    @staticmethod
    def add_fused(points, trips):
        """The fixes of fused= that the error meter of nogps_log.py measures: accurate, not stale, with a course while
        the car drives. Its rows are the TRIP fields as nogps_trip_log.parse_trip() gives them."""
        meter = nogps_trip_log.ErrorMeter()
        for f in trips:
            # A row of the database calls the age of the mark markAge, the TRIP line age.
            row = nogps_trip_log.parse_trip(' '.join('%s=%s' % ('age' if k == 'markAge' else k, v)
                                                     for k, v in f.items() if k != 'ms'))
            row.setdefault('age', '0')
            meter.add(row, f['ms'] / 1000)
            if row.get('ref') != 'fused' or 'err_why' in row or f.get('spoofed') == '1':
                continue
            position = lat_lon(f['fused'])
            age = number(row, 'fused_age')
            if position is not None and age is not None and age <= 2.5:
                points[round(f['ms'] - age * 1000)] = position

    def at(self, ms):
        i = bisect.bisect_left(self.times, ms)
        if i == 0 or i == len(self.times):
            return None
        t0, t1 = self.times[i - 1], self.times[i]
        if t1 - t0 > 2500:
            return None
        k = (ms - t0) / (t1 - t0)
        a, b = self.points[i - 1], self.points[i]
        return a[0] + (b[0] - a[0]) * k, a[1] + (b[1] - a[1]) * k


def error_stats(errors):
    """The median, 90% and shares over 30, 50 and 100 m of the distances from the reference, None without any."""
    if not errors:
        return None
    errors = sorted(errors)
    n = len(errors)
    return dict(n=n, median=errors[n // 2], p90=errors[n * 9 // 10],
                over30=100 * sum(e > 30 for e in errors) / n, over50=100 * sum(e > 50 for e in errors) / n,
                over100=100 * sum(e > 100 for e in errors) / n)


def summary(name, stats):
    if not stats:
        print('%-22s no seconds with the reference' % name)
        return
    print('%-22s %5d s  median %4.0f m  90%% %4.0f m  over 30 m %4.1f%%  over 50 m %4.1f%%  over 100 m %4.1f%%' % (
        name, stats['n'], stats['median'], stats['p90'], stats['over30'], stats['over50'], stats['over100']))


EVENTS = [
    # Before October 16 the car followed apart was "paused by itself".
    ('road lost', r'road is lost after'), ('followed apart off the roads', r'paused by itself|it is followed apart'),
    ('mark waited ahead at a bend', r'road goes away .* the mark is ahead, it waits'),
    ('mark waited ahead at a roundabout', r'come to a roundabout before the car'),
    ('mark put on a road past a roundabout', r'road past the roundabout'),
    ('turn moved to a crossing', r'is moved to the crossing'), ('turn not at a crossing', r'is not at a crossing'),
    ('roundabout or winding road', r'roundabout or a winding'), ('off the roads at a roundabout', r'at a roundabout'),
    ('started backward', r'has started backward'), ('way of a start changed', r'by the accelerometer, it has felt'),
    ('way turned by the sideways pull', r'by the sideways pull'),
    ('mark moved to the road of the car', r'the mark is put on the road going its way'),
    ('no road at the tap', r'^No road at the tap'), ('bend moved', r'^Bend: moved'),
    ('bend told nothing', r'^Bend: tells nothing'),
    ('gentle bend moved', r'^Gentle bend: moved'),
    ('gentle bend told nothing', r'^Gentle bend: tells nothing'),
    ('seconds on another branch of a fork', r'^FORK '),
    ('route asked for', r'Routing session state: \w+ -> RouteBuilding'),
    ('route rebuilt: the car left it', r'Routing session state: RouteNeedRebuild -> RouteRebuilding'),
    ('route rebuilt: the mark put off it', r'^Manual position is off the route'),
    ('route left: the car on a road beside it', r'beside the route, the route is left'),
    ('alternative route followed', r'is on the alternative route'),
    # A turn that fits several roads splits the mark, since October 17.
    ('other mark added', r'^Other mark added'), ('other mark dropped', r'^Other mark dropped'),
    ('mark switched to another road', r'^The car is shown on another road'),
    ('turn place told by the way driven', r'^Turn from .* WAY misses'),
]


# What the database has of EVENTS: the lines that carry a tag and a name (log_line.hpp), the sentences of their rows.
# The others are plain lines of the core, which the importer does not map (or a line of a build older than the tag);
# the route ones are ACTION route rows, whose sentence is "Route state = <new> was <old>".
DB_EVENTS = {
    'road lost', 'followed apart off the roads', 'mark waited ahead at a bend', 'mark waited ahead at a roundabout',
    'mark put on a road past a roundabout', 'turn moved to a crossing', 'bend moved', 'gentle bend moved',
    'seconds on another branch of a fork', 'mark switched to another road', 'turn not at a crossing',
    'roundabout or winding road', 'off the roads at a roundabout', 'way of a start changed', 'no road at the tap',
    'bend told nothing', 'gentle bend told nothing', 'route rebuilt: the mark put off it',
    'route left: the car on a road beside it', 'alternative route followed', 'other mark added', 'other mark dropped',
    'turn place told by the way driven'}
# The tags of these came later than the others: a day of a build without them has none of the rows, which says
# nothing about the trip, so the table leaves such an event out when the database has no row of it.
DB_LATE_EVENTS = DB_EVENTS - {
    'road lost', 'followed apart off the roads', 'mark waited ahead at a bend', 'mark waited ahead at a roundabout',
    'mark put on a road past a roundabout', 'turn moved to a crossing', 'bend moved', 'gentle bend moved',
    'seconds on another branch of a fork', 'mark switched to another road'}
DB_ROUTE_EVENTS = [('route asked for', r'^Route state = RouteBuilding was'),
                   ('route rebuilt: the car left it', r'^Route state = RouteRebuilding was RouteNeedRebuild')]
DB_SECONDS = (('seconds stopped as lost', 'lost'), ('seconds followed apart', 'self'))


def compare_stats(trips, others, replayed, replayed_others, start, end, change, db=False):
    """The trip against the trip driven again from |start| to |end|, ms of the day, as read() gives them, or
    |trips| and |others| as the database gives them, when |db|: then only the events of DB_EVENTS are counted."""
    gps = GpsTrack(trips)
    stats_reference = gps.name

    def errors_of(rows):
        result = {}
        for f in rows:
            if not (start <= f['ms'] <= end) or f.get('src') != 'INERTIAL' or number(f, 'speed', 0) <= 0:
                continue
            position = lat_lon(f.get('pos'))
            truth = gps.at(f['ms'])
            if position and truth:
                result[f['ms'] // 1000] = meters(position, truth)
        return result

    was = errors_of(trips)
    now = errors_of(replayed)
    both = sorted(set(was) & set(now))
    stats = dict(lines=len(replayed), trip_lines=len(trips), reference=stats_reference, errors=[
        ('the trip, all', error_stats(list(was.values()))),
        ('the trip, same seconds', error_stats([was[s] for s in both])),
        ('driven again', error_stats([now[s] for s in both]))])
    stats['seconds'] = [(was[s], now[s]) for s in both]

    # The mark of the trip against the mark driven again, GPS or not.
    original = {f['ms'] // 1000: lat_lon(f.get('pos')) for f in trips if f.get('src') == 'INERTIAL'}
    apart = []
    for f in replayed:
        a, b = original.get(f['ms'] // 1000), lat_lon(f.get('pos'))
        if a and b and number(f, 'speed', 0) > 0 and start <= f['ms'] <= end:
            apart.append(meters(a, b))
    stats['apart'] = error_stats(apart)

    stats['events'] = []
    # The replayed side is always the text of the replay tool, which has no ACTION rows: its route events are the
    # session state lines of EVENTS.
    db_routes = dict(DB_ROUTE_EVENTS)
    rows = [e for e in EVENTS if e[0] in DB_EVENTS or e[0] in db_routes] if db else EVENTS
    # A day of a build without the later tags has none of their rows on the whole day: a 0 of its trip says nothing.
    late_rx = [re.compile(db_routes.get(n, p)) for n, p in rows if n in DB_LATE_EVENTS]
    untagged = db and not any(rx.search(text) for _, text, _ in others for rx in late_rx)
    stats['left_out'] = []
    for name, pattern in rows:
        rx = re.compile(db_routes.get(name, pattern) if db else pattern)
        rx_replayed = re.compile(pattern)
        a = sum(1 for ms, text, _ in others if start <= ms <= end and rx.search(text))
        b = sum(1 for ms, text, _ in replayed_others if start <= ms <= end and rx_replayed.search(text))
        if untagged and a == 0 and name in DB_LATE_EVENTS:
            if b:
                stats['left_out'].append((name, b))
            continue
        stats['events'].append((name, a, b))
    for name, key in (DB_SECONDS if db else DB_SECONDS + (('seconds paused', 'paused'),)):
        a = sum(1 for f in trips if start <= f['ms'] <= end and f.get(key) == '1' and number(f, 'speed', 0) > 0)
        b = sum(1 for f in replayed if start <= f['ms'] <= end and f.get(key) == '1' and number(f, 'speed', 0) > 0)
        stats['events'].append((name, a, b))

    # Where it has changed: the stretches the mark driven again is much closer to GPS or much farther from it.
    stretches = []
    current = None
    for s in both:
        difference = now[s] - was[s]
        kind = 'better' if difference < -change else 'worse' if difference > change else None
        if kind and current and current['kind'] == kind and s - current['to'] <= 3:
            current['to'] = s
            current['was'].append(was[s])
            current['now'].append(now[s])
        elif kind:
            current = dict(kind=kind, start=s, to=s, was=[was[s]], now=[now[s]])
            stretches.append(current)
        else:
            current = None
    stats['stretches'] = [dict(kind=x['kind'], start=x['start'], to=x['to'], was=max(x['was']), now=max(x['now']))
                          for x in stretches if x['to'] - x['start'] >= 2]
    return stats


def compare(args):
    try:
        trips, others = read_db(args, args.day)[:2] if getattr(args, 'db', None) else read(args.logs, args.day)[:2]
    except (ValueError, OSError) as e:
        sys.exit(str(e))
    replayed, replayed_others, _ = read([args.replay], args.day)
    start = parse_clock(args.start) if args.start else 0
    end = parse_clock(args.end) if args.end else 86_400_000
    if not replayed:
        print('nothing is driven again in', args.replay)
        return
    print_compare(compare_stats(trips, others, replayed, replayed_others, start, end, args.change,
                                bool(getattr(args, 'db', None))), args.day,
                  args.change, dates_of(args.logs).get(args.day))


def print_compare(stats, day, change, date=None):
    """|date|: the yyyy-MM-dd of |day|, when it is known, for its set."""
    print('the day %s (%s), driven again: %d s of TRIP lines, the trip had %d' % (
        day, set_of(date or day, held_out_days()), stats['lines'], stats['trip_lines']))
    reference = stats.get('reference', 'GPS')
    print('measured against %s' % ('the fused position of the phone' if reference == 'fused' else 'GPS'))
    for name, errors in stats['errors']:
        summary(name, errors)
    apart = stats['apart']
    if apart:
        print('the two marks apart:   median %.0f m, 90%% %.0f m, over 30 m %.1f%% of %d s' % (
            apart['median'], apart['p90'], apart['over30'], apart['n']))

    print('%-34s %8s %8s' % ('', 'the trip', 'again'))
    for name, a, b in stats['events']:
        print('%-34s %8d %8d' % (name, a, b))
    if stats.get('left_out'):
        print('left out, the trip has no row of the later tags (an older build?): %s' % ', '.join(
            '%s %d' % x for x in stats['left_out']))

    stretches = stats['stretches']
    print('stretches of 3 s or longer changed by more than %d m: better %d (%d s), worse %d (%d s)' % (
        change, sum(x['kind'] == 'better' for x in stretches),
        sum(x['to'] - x['start'] + 1 for x in stretches if x['kind'] == 'better'),
        sum(x['kind'] == 'worse' for x in stretches),
        sum(x['to'] - x['start'] + 1 for x in stretches if x['kind'] == 'worse')))
    for x in stretches:
        print('  %s %3d s %-6s  the trip %4.0f m, again %4.0f m from %s at the worst' % (
            clock(x['start'] * 1000), x['to'] - x['start'] + 1, x['kind'], x['was'], x['now'], reference))


def run_day(args, day):
    """Makes the input of the day, drives it with the tool and compares it with the trip: the compare of the day and
    the seconds the tool took, or None and what went wrong."""
    base = os.path.join(args.output, day)
    try:
        trips, others = read_db(args, day)[:2] if getattr(args, 'db', None) else read(args.logs, day)[:2]
    except (ValueError, OSError) as e:
        return day, None, str(e), None
    wrong = wrong_maps(args, others)
    if wrong:
        return day, None, wrong, None
    day_args = argparse.Namespace(logs=args.logs, day=day, start=args.start, end=args.end, output=base + '-in.txt',
                                  no_taps=args.no_taps, no_route=args.no_route, fresh=args.fresh)
    with contextlib.redirect_stdout(io.StringIO()):
        if getattr(args, 'db', None):
            try:
                make_input_db(day_args, db_of(args.db, args.phone, args.logs, day))
            except (ValueError, OSError) as e:
                return day, None, str(e), None
        else:
            make_input(day_args)
    source = getattr(day_args, 'calibration_source', None)
    if not os.path.exists(day_args.output):
        return day, None, 'no box data', source
    out = base + '-out.txt'
    command = [args.tool, '--data_path', args.data_path, '--resources_path', args.resources_path]
    if args.settings:
        command += ['--settings', args.settings]
    started = time.monotonic()
    with open(base + '-tool.log', 'w') as log:
        code = subprocess.run(command + [day_args.output, out], stdout=log, stderr=subprocess.STDOUT).returncode
    seconds = time.monotonic() - started
    # A day the tool has not driven to the end is not compared: the other days are.
    if code != 0 or not os.path.exists(out + '.done'):
        return day, None, 'the tool has not driven it to the end, exit code %d: see %s-tool.log' % (code, base), source
    replayed, replayed_others, _ = read([out], day)
    start = parse_clock(args.start) if args.start else 0
    end = parse_clock(args.end) if args.end else 86_400_000
    stats = compare_stats(trips, others, replayed, replayed_others, start, end, args.change,
                          bool(getattr(args, 'db', None)))
    with open(base + '-compare.txt', 'w') as f, contextlib.redirect_stdout(f):
        print_compare(stats, day, args.change, dates_of(args.logs).get(day))
    return day, stats, seconds, source


def warn_builds(paths):
    """Tells on stderr when the logs were written by builds of other commits than the checkout of this script: the
    mark of the trip then came from other rules than the replay has."""
    here = subprocess.run(['git', '-C', os.path.dirname(os.path.abspath(__file__)), 'rev-parse', '--short=8', 'HEAD'],
                          capture_output=True, text=True)
    if here.returncode != 0:
        return
    commits = set()
    for path in nogps_trip_log.log_files(paths):
        try:
            commit = nogps_trip_log.read_header(path).get('commit')
        except nogps_trip_log.LogFormatError:
            continue
        # git describe --dirty: "abcdef12-dirty" is a build with changes; 00000000 is a build made without git.
        m = re.fullmatch(r'([0-9a-f]{7,40})(-dirty)?', commit or '')
        if m and set(m.group(1)) != {'0'}:
            commits.add(m.group(1)[:8] + (m.group(2) or ''))
    others = sorted(commits - {here.stdout.strip()})
    if others:
        print('note: the logs are of the builds %s, this checkout is %s: the "trip" columns are of those rules' % (
            ', '.join(others), here.stdout.strip()), file=sys.stderr)


def run(args):
    """Drives the days with nogps_replay_tool, a few at a time, and prints a line of compare a day."""
    os.makedirs(args.output, exist_ok=True)
    held_out = held_out_days()
    dates = dates_of(args.logs)
    days_to_run = sorted(set(args.day) if args.day else trip_days(args.logs))
    warn_builds(args.logs)
    started = time.monotonic()
    with concurrent.futures.ProcessPoolExecutor(max_workers=args.jobs) as pool:
        results = list(pool.map(run_day, [args] * len(days_to_run), days_to_run))

    def median_p90(stats):
        return '%5.0f %5.0f' % (stats['median'], stats['p90']) if stats else '    -     -'

    print('%-5s %-9s %6s %11s %11s %11s %9s %6s %s' % (
        'day', 'set', 'TRIP s', 'trip m', 'again m', 'apart m', 'lost', 'tool s', 'ref'))
    print('%-5s %-9s %6s %11s %11s %11s %9s %6s %s' % (
        '', '', '', 'med   90%', 'med   90%', 'med   90%', 'trip/new', '', ''))
    for name in ('held out', 'made from'):
        seconds = []
        count = 0
        for day, stats, tool_seconds, _ in results:
            if set_of(dates.get(day, day), held_out) != name:
                continue
            if not stats:
                print('%-5s %-9s %s' % (day, name, tool_seconds))
                continue
            count += 1
            seconds += stats['seconds']
            errors = dict(stats['errors'])
            lost = next((a, b) for event, a, b in stats['events'] if event == 'road lost')
            print('%-5s %-9s %6d %s %s %s %4d/%-4d %6.0f %s' % (
                day, name, stats['lines'], median_p90(errors['the trip, same seconds']),
                median_p90(errors['driven again']), median_p90(stats['apart']), lost[0], lost[1], tool_seconds,
                stats['reference']))
        if count:
            print('%-15s %6d %s %s   (%d days)' % (
                name + ', all', len(seconds), median_p90(error_stats([was for was, _ in seconds])),
                median_p90(error_stats([now for _, now in seconds])), count))
    # The log wins, the settings only fill what it does not carry.
    print('calibration:', '; '.join('%s %s' % (day, source or '-') for day, _, _, source in results))
    print('driven in %.0f s, the files are in %s' % (time.monotonic() - started, args.output))


DB_HELP = ('the folder of the databases of nogps_logs.py import, the default: the input, the trip to compare with '
           'and the maps are read from them, the tables and the keys, not from the text of the logs')
LOGS_HELP = 'the trip logs of the application: files or a folder of them, logs or logs/<phone>'


def add_db_arguments(sub):
    sub.add_argument('--db', help=DB_HELP)
    sub.add_argument('--text', action='store_true', help='read the text of the logs, as before the databases')


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest='command', required=True)
    sub = commands.add_parser('days')
    sub.add_argument('logs', nargs='+', help=LOGS_HELP)
    sub = commands.add_parser('run')
    sub.add_argument('logs', nargs='+', help=LOGS_HELP)
    sub.add_argument('--tool', required=True, help='nogps_replay_tool of a build with optimized C++')
    sub.add_argument('--data_path', required=True, help='the .mwm files of one version, or a folder of them')
    sub.add_argument('--resources_path', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..',
                                                                  'data'), help='the data folder of the repository')
    sub.add_argument('--settings', help='settings.ini of the app: what it has learned about the car')
    sub.add_argument('--day', action='append', help='MM-DD, as the lines of the log begin; all days without it')
    sub.add_argument('--from', dest='start', help='HH:MM[:SS]')
    sub.add_argument('--to', dest='end', help='HH:MM[:SS]')
    sub.add_argument('-j', '--jobs', type=int, default=os.cpu_count(), help='days driven at a time')
    sub.add_argument('-o', '--output', required=True, help='the folder of the files of the run, not for git')
    sub.add_argument('--no-taps', action='store_true', help='only the mark every trip starts with')
    sub.add_argument('--no-route', action='store_true', help='without the routes the user asked for')
    sub.add_argument('--fresh', action='store_true', help='drive the trips as the first ones: no speed scale or '
                                                          'tables from the settings')
    add_db_arguments(sub)
    sub.add_argument('--any-maps', action='store_true', help='drive a day logged on maps of another version')
    sub.add_argument('--change', type=float, default=15, help='meters that count as a change')
    for name in ('input', 'compare'):
        sub = commands.add_parser(name)
        sub.add_argument('logs', nargs='+', help=LOGS_HELP)
        sub.add_argument('--day', required=True, help='MM-DD, as the lines of the log begin')
        sub.add_argument('--from', dest='start', help='HH:MM[:SS]')
        sub.add_argument('--to', dest='end', help='HH:MM[:SS]')
        if name == 'input':
            sub.add_argument('-o', '--output', default='nogps-replay-in.txt')
            sub.add_argument('--no-taps', action='store_true', help='only the mark every trip starts with')
            sub.add_argument('--no-route', action='store_true', help='without the routes the user asked for')
            sub.add_argument('--fresh', action='store_true', help='drive the trip as the first one')
            add_db_arguments(sub)
        else:
            add_db_arguments(sub)
            sub.add_argument('--replay', required=True, help='nogps-replay-out.txt of the application')
            sub.add_argument('--change', type=float, default=15, help='meters that count as a change')
    args = parser.parse_args()
    try:
        by_phone = nogps_trip_log.files_by_phone(args.logs)
    except nogps_trip_log.LogFormatError as e:
        parser.error(str(e))
    if not by_phone:
        parser.error('no .log files in %s' % ', '.join(args.logs))
    if args.command == 'compare' and len(by_phone) > 1:
        parser.error('the logs of %s: compare takes one phone, as it takes one replay' % ', '.join(sorted(by_phone)))
    if args.command in ('run', 'input', 'compare'):
        if args.text and args.db:
            parser.error('--db and --text exclude each other')
        if args.text:
            args.db = None
        elif not args.db:
            args.db = default_db([p for paths in by_phone.values() for p in paths])
            if not args.db:
                parser.error('no db folder next to the logs: `nogps_logs.py import` makes it, or give --db, or --text')
    for phone, paths in sorted(by_phone.items()):
        phone_args = argparse.Namespace(**vars(args))
        phone_args.logs = paths
        phone_args.phone = phone
        if args.command == 'days':
            print('phone', phone)
            days(phone_args)
        elif args.command == 'run':
            print('phone', phone)
            phone_args.output = os.path.join(args.output, phone)
            run(phone_args)
        elif args.command == 'input':
            if len(by_phone) > 1:
                stem, ext = os.path.splitext(args.output)
                phone_args.output = '%s-%s%s' % (stem, phone, ext)
            if args.db:
                try:
                    make_input_db(phone_args, db_of(args.db, phone, paths, args.day))
                except (ValueError, OSError) as e:
                    parser.error(str(e))
            else:
                make_input(phone_args)
        else:
            compare(phone_args)


if __name__ == '__main__':
    main()
