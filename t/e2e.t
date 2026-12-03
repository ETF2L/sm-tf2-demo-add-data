#!/usr/bin/env perl
# Copyright 2026 ETF2L Contributors, Dave
#
# The end-to-end test of the demoadddata extension against a running server
# with the extension and the test plugin of tests/demo-add-data-test/, such
# as tf2-mini-server in CI. It drives the server over RCON while SourceTV
# records demos, and reads the demos back with Games::TF2::Demo. See the POD
# at the end.

use v5.36;
use FindBin qw($RealBin);
use lib "$RealBin/lib";

use List::Util qw(all any uniq);
use POSIX      qw(fmod);
use Readonly;
use Syntax::Keyword::Defer;
use Test2::V0;
use Time::HiRes qw(sleep time);

use DemoAddData::Test::Demo;
use DemoAddData::Test::DemoFiles;
use DemoAddData::Test::Rcon;

Readonly my $LOCAL_PORT     => 27915;
Readonly my $LOCAL_PASSWORD => 'tf2dev';
Readonly my $LOCAL_DEMOS    => "$RealBin/../server/demos";
Readonly my $EXTENSION_NAME => 'Demo Add Data';
Readonly my $TEST_PLUGIN    => 'demo-add-data-test';
Readonly my @DECLARED       => qw(e2e small state);
Readonly my $MAP            => 'cp_badlands';
Readonly my $OTHER_MAP      => 'cp_sunshine';

# Waiting: polls every POLL seconds; a recording runs GAP ticks between
# writes that must land on different ticks, and MARGIN ticks past the last
# tick a check puts something at.
Readonly my $POLL_SECONDS      => 0.1;
Readonly my $TICK_SECONDS      => 10;
Readonly my $REWRITE_SECONDS   => 10;
Readonly my $MAP_SECONDS       => 60;
Readonly my $GAP_TICKS         => 10;
Readonly my $MARGIN_TICKS      => 33;
Readonly my $NO_PLUGIN_SECONDS => 0.5;

# The circle of sm_demodata_poses: one turn a second, 64 units above the
# center; the test plugin computes the same.
Readonly my @POSE_CENTER         => (0.0, 0.0, 0.0);
Readonly my $POSE_RADIUS         => 128.0;
Readonly my $POSE_HEIGHT         => 64.0;
Readonly my $POSE_TICKS_PER_TURN => 66;
Readonly my $POSE_FIRST          => 30;
Readonly my $POSE_LAST           => 90;
Readonly my $ORIGIN_FIRST        => 118;
Readonly my $ORIGIN_LAST         => 122;
Readonly my @ORIGIN_ONLY         => (50.0, 60.0, 70.0);
Readonly my $ORIGIN_TOLERANCE    => 0.2;
Readonly my $ANGLE_TOLERANCE     => 0.5;
Readonly my $ANGLE_LIMIT         => 11796480;
Readonly my $PI                  => 4 * atan2(1, 1);

my $rcon = DemoAddData::Test::Rcon->new(
	host     => $ENV{DEMO_ADD_DATA_E2E_HOST}     // '127.0.0.1',
	port     => $ENV{DEMO_ADD_DATA_E2E_PORT}     // $LOCAL_PORT,
	password => $ENV{DEMO_ADD_DATA_E2E_PASSWORD} // $LOCAL_PASSWORD,
);
my $files =
  defined $ENV{DEMO_ADD_DATA_E2E_CONTAINER}
  ? DemoAddData::Test::DemoFiles->new(container => $ENV{DEMO_ADD_DATA_E2E_CONTAINER})
  : DemoAddData::Test::DemoFiles->new(directory => $ENV{DEMO_ADD_DATA_E2E_DEMOS} // $LOCAL_DEMOS);

ok(defined extensionNumber(), 'the extension is loaded') or bail_out('the extension is not loaded');

{
	my $hibernation = cvar('tf_allow_server_hibernation');
	defer {
		$rcon->run('tv_stoprecord');
		$rcon->run(qq{tf_allow_server_hibernation "$hibernation"});
	}

	# An empty server sleeps and writes no demo frames.
	$rcon->run('tf_allow_server_hibernation 0; tv_stoprecord');

	subtest 'records'            => \&checkRecords;
	subtest 'client records'     => \&checkClientRecords;
	subtest 'the next demo'      => \&checkNextDemo;
	subtest 'stateful tables'    => \&checkState;
	subtest 'a late load'        => \&checkLateLoad;
	subtest 'no declared tables' => \&checkWithoutTables;
	subtest 'too many tables'    => \&checkTooManyTables;
	subtest 'another map'        => \&checkOtherMap;
	subtest 'events'             => \&checkEvents;
	subtest 'no events'          => \&checkWithoutEvents;
	subtest 'a failed rewrite'   => \&checkFailedRewrite;
	subtest 'a restart'          => \&checkRestart;
	subtest 'tv_record twice'    => \&checkRecordTwice;
	subtest 'an unload'          => \&checkUnload;
	subtest 'poses'              => \&checkPoses;
	subtest 'shared stocks'      => \&checkStocks;
}

done_testing;

sub checkRecords () {
	my $refused = $rcon->run('sm_demodata_write e2e early "nobody records"');
	like($refused, qr/not recording/, 'a record without a recording is not recording');
	is([ status('e2e') ], [ 0, 0 ], 'DemoIsRecording and InDemo are false without a recording');
	is(demoTick(),        -1,       'DemoGetRecordingTick is -1 without a recording');
	like($rcon->run('sm_demodata_path'), qr/\[demodata\] path 0 ""/, 'DemoGetRecordingPath is false without a recording');

	record('e2e-records');
	is([ status('e2e') ], [ 1, 1 ], 'DemoIsRecording and InDemo are true while recording');
	like($rcon->run('sm_demodata_path'), qr/\[demodata\] path 1 "demos\/e2e-records\.dem"/, 'DemoGetRecordingPath is the demo while recording');
	my $firstTick = writtenTick($rcon->run('sm_demodata_write e2e hello "first record"'));
	waitTicks($GAP_TICKS);
	my $burstTick = writtenTick($rcon->run('sm_demodata_burst e2e 7'));
	$rcon->run('sm_demodata_hex e2e binary 00ff0180');
	$rcon->run('sm_demodata_hex e2e empty ""');
	my $numbers = $rcon->run('sm_demodata_numbers e2e numbers');
	$rcon->run('sm_demodata_series e2e 5 7');
	waitFor('the end of the series', $TICK_SECONDS, sub { (demoTickAndSeries())[1] == 0 });
	waitTicks($GAP_TICKS);
	$rcon->run('sm_demodata_write e2e MixedCase "folded"');
	my $badKey  = $rcon->run('sm_demodata_badkey e2e');
	my $upper   = $rcon->run('sm_demodata_declare E2E');
	my @replies = map { $rcon->run("sm_demodata_write small $_ $_") } qw(one two three);
	$rcon->run('sm_demodata_write small one again');
	$rcon->run('sm_demodata_declare late');
	my $late       = $rcon->run('sm_demodata_write late key "declared too late"');
	my @lateStatus = status('late');
	my $lastTick   = writtenTick($rcon->run('sm_demodata_write e2e last "last record"'));
	my $stopped    = $rcon->run('tv_stoprecord');

	unlike($badKey, qr/\[demodata\]/, 'a key that is not UTF-8 is refused');
	ok($upper =~ /"e2e" is already declared/ && $upper !~ /\[demodata\] declared/, 'a table name differing only in case is taken')
	  or diag($upper);
	like($replies[2], qr/no room for the key/,                              "a key beyond the table's limit is told");
	like($numbers,    qr/record of 11 bytes/,                               'DemoRecord.Length counts the bytes put');
	like($stopped,    qr/recording stopped, a record now is not recording/, 'the stopped forward fires and takes no more records');

	my $demo = readDemo('e2e-records') or return;
	is($demo->tables, [@DECLARED], 'the demo has the tables declared before it started, in their order');

	my @records  = $demo->recordsOf('e2e');
	my @keys     = map { $_->{key} } @records;
	my @expected = (qw(started hello), (map { 'burst' . $_ % 3 } 0 .. 6), qw(binary empty numbers), ('servertick') x 5, qw(mixedcase last));
	is(\@keys, \@expected, 'every record is there in order');
	ok($keys[0] eq 'started' && $records[0]{tick} == 0, "the start forward's record is the first, at tick 0");
	is([ $demo->texts('e2e', 'hello'), $demo->texts('e2e', 'last') ], [ 'first record', 'last record' ], 'texts are kept');
	is([ $demo->texts('e2e', 'mixedcase') ],                          ['folded'],                        'keys are folded to lower case');

	my @burst = grep { $_->{key} =~ /^burst/ } @records;
	is([ map { $_->{data} } @burst ],          [ map { "burst record $_" } 0 .. 6 ], 'records with the same key in one tick are all there');
	is(scalar(uniq map { $_->{tick} } @burst), 1,                                    'records of one tick share its tick');

	is([ $demo->texts('e2e', 'binary') ],  ["\x00\xff\x01\x80"],                  'bytes are kept');
	is([ $demo->texts('e2e', 'empty') ],   [''],                                  'an empty record is kept');
	is([ $demo->texts('e2e', 'numbers') ], [ pack('C s< L< f<', 1, -2, 3, 0.5) ], 'the builder writes little-endian numbers');

	my %tickOf = map { $_->{key} => $_->{tick} } @records;
	ok($tickOf{burst0} - $tickOf{hello} == $burstTick - $firstTick && $tickOf{last} - $tickOf{hello} == $lastTick - $firstTick, 'demo ticks are as far apart as the server ticks')
	  or diag("demo $tickOf{hello} $tickOf{burst0} $tickOf{last}, server $firstTick $burstTick $lastTick");

	my @series  = map      { [ $_->{tick}, $_->{data} ] } grep { $_->{key} eq 'servertick' } @records;
	my @steps   = map      { $series[$_][0] - $series[ $_ - 1 ][0] } 1 .. $#series;
	my @offsets = uniq map { $_->[1] - $_->[0] } @series;
	ok(@series == 5 && (all { $_ == 7 } @steps) && @offsets == 1, 'a record every 7 ticks has demo ticks 7 apart')
	  or diag(join ' ', map { "$_->[0]:$_->[1]" } @series);

	is([ $demo->texts('small') ], [qw(one two again)], 'a table takes no more keys than declared');
	ok($late =~ /not in the demo/ && "@lateStatus" eq '1 0' && !(any { $_ eq 'late' } $demo->tables->@*), 'a table declared during a recording is not in that demo')
	  or diag($late);
	is([ $demo->texts('e2e', 'stopped') ], [], 'nothing is written after the stopped forward');
	return;
}

sub checkClientRecords () {
	record('e2e-client');
	my $reply = $rcon->run('sm_demodata_client e2e "for the client"');
	$rcon->run('tv_stoprecord');

	my ($userId) = $reply =~ /user id (\d+): string written, record written/;
	ok(defined $userId, 'WriteStringForClient and WriteForClient write for the SourceTV client') or diag($reply);
	return unless defined $userId;
	my $demo = readDemo('e2e-client') or return;
	is([ $demo->texts('e2e', $userId) ], [ 'for the client', pack('L<', $userId) ], "the client's records are keyed by its user id");
	return;
}

sub checkNextDemo () {
	record('e2e-next');
	$rcon->run('sm_demodata_write late key "now it is there"');
	$rcon->run('tv_stoprecord');
	my $demo = readDemo('e2e-next') or return;
	is($demo->tables,            [ @DECLARED, 'late' ], 'the table declared during the last recording is in the next demo');
	is([ $demo->texts('late') ], ['now it is there'],   'its record is there');
	my @started = $demo->texts('e2e', 'started');
	is(scalar @started, 1, 'the start forward wrote once');
	return;
}

sub checkState () {
	$rcon->run('sm_demodata_write state map cp_badlands');
	$rcon->run('sm_demodata_write state gone "removed later"');
	record('e2e-state');
	$rcon->run('sm_demodata_write state map cp_changed');
	$rcon->run('sm_demodata_write state gone ""');
	$rcon->run('tv_stoprecord');
	record('e2e-state-next');
	waitTicks($GAP_TICKS);
	$rcon->run('tv_stoprecord');

	my $demo  = readDemo('e2e-state')      or return;
	my $next  = readDemo('e2e-state-next') or return;
	my @first = sort map { "$_->{tick} $_->{key} $_->{data}" } ($demo->recordsOf('state'))[ 0 .. 1 ];
	is(\@first,                                                                 [ '0 gone removed later', '0 map cp_badlands' ], 'a stateful table starts the demo with what was written before it');
	is([ map { "$_->{tick} $_->{key} $_->{data}" } $next->recordsOf('state') ], ['0 map cp_changed'],                            'the next demo starts with the last records, without the removed key');
	return;
}

sub checkLateLoad () {
	record('e2e-late-load');
	$rcon->run('sm_demodata_write e2e before "before the reload"');
	$rcon->run("sm plugins unload $TEST_PLUGIN");
	$rcon->run('sm exts unload ' . extensionNumber());
	my $unloaded = !defined extensionNumber();
	$rcon->run("sm plugins load $TEST_PLUGIN");
	waitForTestPlugin();
	my $tick    = demoTick();
	my $refused = $rcon->run('sm_demodata_write e2e after "after the reload"');
	$rcon->run('tv_stoprecord');

	ok($unloaded && defined extensionNumber(), 'the extension unloads and loads again');
	is($tick, -1, 'DemoGetRecordingTick is -1 for a recording whose start the extension did not see');
	like($refused, qr/not recording/, 'a record of an extension loaded during a recording is not recording');
	my $demo = readDemo('e2e-late-load') or return;
	is([ $demo->texts('e2e', 'before') ], ['before the reload'], 'the record before the reload is there');
	is([ $demo->texts('e2e', 'after') ],  [],                    'an extension loaded during a recording stays out of that demo');
	return;
}

sub checkWithoutTables () {
	$rcon->run("sm plugins unload $TEST_PLUGIN");
	record('e2e-no-tables');

	# Without the test plugin no command tells the demo tick.
	sleep($NO_PLUGIN_SECONDS);
	$rcon->run('tv_stoprecord');
	$rcon->run("sm plugins load $TEST_PLUGIN");
	waitForTestPlugin();
	my $demo = readDemo('e2e-no-tables') or return;
	ok(!$demo->tables->@* && !$demo->records->@*, 'without declared tables a demo has none');
	return;
}

sub checkTooManyTables () {
	my @extra = map { sprintf 't%02d', $_ } 1 .. 10;
	$rcon->run("sm_demodata_declare $_ 2") foreach @extra;
	record('e2e-too-many');
	my $leftOut = $rcon->run("sm_demodata_write $extra[-1] key x");
	$rcon->run("sm_demodata_write $extra[-2] key x");
	$rcon->run('tv_stoprecord');
	$rcon->run("sm plugins reload $TEST_PLUGIN");
	waitForTestPlugin();

	my $demo = readDemo('e2e-too-many') or return;
	is($demo->tables, [ @DECLARED, @extra[ 0 .. $#extra - 1 ] ], 'the tables declared first are in the demo, the last left out');
	like($leftOut, qr/not in the demo/, 'a record of the table left out is not in the demo');
	is([ $demo->texts($extra[-2]) ], ['x'], 'the last table in the demo takes records');
	return;
}

sub checkOtherMap () {
	changeMap($OTHER_MAP);
	record('e2e-other-map');
	$rcon->run('sm_demodata_write small note "on the other map"');
	$rcon->run('tv_stoprecord');
	changeMap($MAP);

	my $demo = readDemo('e2e-other-map') or return;
	is($demo->tables,             [@DECLARED],          "on $OTHER_MAP the demo has the declared tables");
	is([ $demo->texts('small') ], ['on the other map'], "on $OTHER_MAP the records are in the right tables");
	my @started = $demo->texts('e2e', 'started');
	is(scalar @started, 1, "on $OTHER_MAP the start forward wrote once");
	return;
}

sub checkEvents () {
	like($rcon->run('sm_demodata_event 0 1'), qr/event not recording/, 'an event without a recording is not recording');

	record('e2e-events');
	waitForDemoTick(120 + $MARGIN_TICKS);
	my @replies = map { $rcon->run($_) } (
		'sm_demodata_event 10 2',
		'sm_demodata_event 0 1',
		'sm_demodata_event 10 3',
		'sm_demodata_event 100 4',
		'sm_demodata_event -1 5',
		'sm_demodata_event 1000000 6',
		'sm_demodata_event_at_stop 120 7',
	);
	my @tooLong = map { $rcon->run("sm_demodata_long_event 10 $_") } (300, 2000);
	$rcon->run('sm_demodata_write e2e kept "a record next to the events"');
	ok((all { /event added/ } @replies[ 0 .. 3 ]),       'events up to the current tick are added')              or diag(@replies[ 0 .. 3 ]);
	ok((all { /tick out of range/ } @replies[ 4 .. 5 ]), 'ticks before 0 and after the current one are refused') or diag(@replies[ 4 .. 5 ]);
	ok((all { /long event too long/ } @tooLong),         'an event of more than 2047 bits is too long, also one that overflows the serialization')
	  or diag(@tooLong);

	my ($pending, @reports) = rewritesAfterStop('e2e-events');
	ok($pending, 'the stopped demo is pending');
	is(\@reports, ['demos/e2e-events.dem success'], 'OnDemoRewritten reports its success');
	like($rcon->run('sm_demodata_pending demos/e2e-events.dem'), qr/pending 0/, 'the demo is no longer pending after the report');

	my $demo = readDemo('e2e-events', eventNames => ['hltv_chase']) or return;
	is([ chases($demo) ], [ '0 1', '10 2', '10 3', '100 4', '120 7' ], 'every event is at its tick, those of a tick in their order, the one of the stop last');
	my $values = $demo->events->[0]{values} // {};
	is([ $values->@{qw(distance theta phi ineye)} ], [ 96, 30, 20, 1 ],               'an event keeps its fields');
	is([ $demo->texts('e2e', 'kept') ],              ['a record next to the events'], 'the records are still there');
	return;
}

sub checkWithoutEvents () {
	record('e2e-no-events');
	waitTicks($GAP_TICKS);
	my ($pending, @reports) = rewritesAfterStop('e2e-no-events');
	ok(!$pending && !@reports, 'a recording without events is not pending and not rewritten') or diag(@reports);
	my $demo = readDemo('e2e-no-events', eventNames => ['hltv_chase'])                        or return;
	is($demo->events, [], 'the demo without events has none');
	return;
}

sub checkFailedRewrite () {
	record('e2e-failed');
	$files->block('e2e-failed');
	my ($pending, @reports);
	{
		defer { $files->unblock('e2e-failed') }
		waitForDemoTick(10);
		$rcon->run('sm_demodata_event 10 1');
		($pending, @reports) = rewritesAfterStop('e2e-failed');
	}
	ok($pending, 'the demo of a rewrite that will fail is pending');
	is(\@reports, ['demos/e2e-failed.dem failure'], 'a rewrite that cannot write reports failure');
	my $demo = readDemo('e2e-failed', eventNames => ['hltv_chase']) or return;
	is($demo->events, [], 'the demo of a failed rewrite stays as it was');
	return;
}

sub checkRestart () {
	record('e2e-restart');
	waitForDemoTick(10);
	$rcon->run('sm_demodata_event 10 1');
	$rcon->run('sm_demodata_rewrites');
	my $mark = errorLogEnd();

	# In one command, so that the rewrite is still waiting for its job.
	$rcon->run('tv_stoprecord; tv_record demos/e2e-restart');
	my @reports = waitForRewrites();
	my @errors  = errorsSince($mark);
	$rcon->run('sm_demodata_write e2e restarted "in the new recording"');
	waitTicks($GAP_TICKS);
	my ($pending, @newReports) = rewritesAfterStop('e2e-restart');

	is(\@reports, ['demos/e2e-restart.dem failure'], 'a recording restarted on the file of a pending rewrite drops it, OnDemoRewritten reports failure');
	my $dropped = qr{The demo demos/e2e-restart\.dem is not rewritten, its events and poses are lost: a new recording reuses the file};
	is(scalar(grep { /$dropped/ } @errors), 1, 'the error log names the demo of the dropped rewrite') or diag(@errors);
	ok(!$pending && !@newReports, 'the new recording, without events, is not rewritten')              or diag(@newReports);
	my $demo = readDemo('e2e-restart', eventNames => ['hltv_chase'])                                  or return;
	is($demo->events,                        [],                       'the new recording has none of the events of the old one');
	is([ $demo->texts('e2e', 'restarted') ], ['in the new recording'], 'the new recording keeps its records');
	return;
}

sub checkRecordTwice () {
	record('e2e-record-twice');
	waitForDemoTick(10);
	$rcon->run('sm_demodata_event 10 1');
	my $refused = $rcon->run('tv_record demos/e2e-record-twice');
	my $tick    = demoTick();
	my ($pending, @reports) = rewritesAfterStop('e2e-record-twice');

	like($refused, qr/already recording/, 'tv_record of the file being recorded is refused by the engine') or diag($refused);
	ok($tick >= 10, 'the recording goes on');
	ok($pending && "@reports" eq 'demos/e2e-record-twice.dem success', 'its rewrite stays and succeeds') or diag(@reports);
	my $demo = readDemo('e2e-record-twice', eventNames => ['hltv_chase']) or return;
	is([ chases($demo) ], ['10 1'], 'the demo has its event');
	return;
}

sub checkUnload () {
	my $mark = errorLogEnd();
	record('e2e-unload-pending');
	waitForDemoTick(10);
	$rcon->run('sm_demodata_event 10 1');
	$rcon->run("sm plugins unload $TEST_PLUGIN");

	# In one command, so that the rewrite is still waiting for its job.
	$rcon->run('tv_stoprecord; sm exts unload ' . extensionNumber());
	$rcon->run("sm plugins load $TEST_PLUGIN");
	waitForTestPlugin();

	record('e2e-unload-recording');
	waitForDemoTick(10);
	$rcon->run('sm_demodata_event 10 1');
	$rcon->run("sm plugins unload $TEST_PLUGIN");
	$rcon->run('sm exts unload ' . extensionNumber());
	$rcon->run("sm plugins load $TEST_PLUGIN");
	waitForTestPlugin();
	$rcon->run('tv_stoprecord');
	my @errors = errorsSince($mark);

	my $notDone = qr{The demo demos/e2e-unload-pending\.dem stays as it was, its events and poses are not in it: the extension unloaded before its rewrite};
	my $lost    = qr{The demo demos/e2e-unload-recording\.dem is not rewritten, its 1 events and 0 poses are lost: the extension unloaded during its recording};
	is(scalar(grep { /$notDone/ } @errors), 1, 'the error log names the demo whose rewrite was pending at the unload')       or diag(@errors);
	is(scalar(grep { /$lost/ } @errors),    1, 'the error log names the demo whose recording lost its events at the unload') or diag(@errors);
	foreach my $name (qw(e2e-unload-pending e2e-unload-recording)) {
		my $demo = readDemo($name, eventNames => ['hltv_chase']) or next;
		is($demo->events, [], "the demo $name stays without its events");
	}
	return;
}

sub checkStocks () {
	my $mark   = errorLogEnd();
	my $reply  = $rcon->run('sm_demodata_stocks');
	my @errors = errorsSince($mark);

	my %lengths = $reply =~ /\[demodata\] utf8 length (\w+) (\d+)/g;
	is(\%lengths, {stray => 2, truncated => 3, cut => 1, valid => 10}, 'DemoAdd_Utf8Length counts a byte that is not UTF-8 as a character, stops at the end and cuts between characters');
	my %escaped = $reply =~ /\[demodata\] escape (\w+) ([0-9a-f]+)/g;
	is(\%escaped, {stray => '61bf002e2e2e2e2e', truncated => '615c74f09f98002e', cut => 'c3a9002e2e2e2e2e'}, 'DemoAdd_Escape writes nothing past the end of the text and cuts between characters');
	like($reply, qr{\[demodata\] names loaded 1: first\|second\|third\|fourth\|y{15}\|a/b$}m, 'DemoAdd_LoadNameList reads every line whole, a long comment or blank space too');
	my @tooLong = map { /names\.txt: "(\w+)\.\.\." is longer than 15 bytes and left out/ ? $1 : () } @errors;
	is(\@tooLong, [ 'x' x 15, 'y' x 15 ], 'a name too long for the list is logged once, also on a line longer than a read') or diag(@errors);
	return;
}

sub checkPoses () {
	my ($entity) = $rcon->run("sm_demodata_pose_entity @POSE_CENTER") =~ /pose entity (\d+)/;
	ok(defined $entity, 'the test plugin spawns the pose entity') or return;
	like(poses(0, 0, $POSE_RADIUS), qr/0 set, 1 not recording/, 'a pose without a recording is not recording');

	record('e2e-poses');
	waitForDemoTick($ORIGIN_LAST + $MARGIN_TICKS);

	# The circle's poses replace the one of the largest yaw.
	my $mark        = errorLogEnd();
	my @yawReplies  = map  { $rcon->run("sm_demodata_pose_yaw $POSE_FIRST $_") } ($ANGLE_LIMIT - 1, $ANGLE_LIMIT, -$ANGLE_LIMIT);
	my @angleErrors = grep { /The angles \(.*\) has a value that is not finite or of magnitude $ANGLE_LIMIT or more/ } errorsSince($mark);
	ok(
		$yawReplies[0] =~ /pose yaw set/ && !(any { /\[demodata\]/ } @yawReplies[ 1 .. 2 ]) && @angleErrors == 2,
		"an angle of magnitude $ANGLE_LIMIT degrees or more is a native error, one below is set"
	) or diag(@yawReplies, @angleErrors);
	my @replies       = (poses($POSE_FIRST, $POSE_LAST, 2 * $POSE_RADIUS), poses($POSE_FIRST, $POSE_LAST, $POSE_RADIUS), poses(-1, -1, $POSE_RADIUS), poses(1000000, 1000000, $POSE_RADIUS),);
	my @originReplies = map { $rcon->run("sm_demodata_pose_origin $_ @ORIGIN_ONLY") } $ORIGIN_FIRST .. $ORIGIN_LAST;
	$rcon->run('sm_demodata_event 10 2');
	my $count = $POSE_LAST - $POSE_FIRST + 1;
	ok((all { /$count set, 0 not recording, 0 tick out of range/ } @replies[ 0 .. 1 ]) && (all { /pose origin set/ } @originReplies),
		'poses up to the current tick are set, also again for the same ticks')
	  or diag(@replies[ 0 .. 1 ]);
	ok((all { /0 set, 0 not recording, 1 tick out of range/ } @replies[ 2 .. 3 ]), 'pose ticks before 0 and after the current one are refused')
	  or diag(@replies[ 2 .. 3 ]);

	my ($pending, @reports) = rewritesAfterStop('e2e-poses');
	ok($pending && "@reports" eq 'demos/e2e-poses.dem success', 'a demo with poses is pending and rewritten') or diag(@reports);
	my $demo = readDemo('e2e-poses', eventNames => ['hltv_chase'], entity => $entity)                         or return;

	my @frames     = $demo->poses->@*;
	my @posed      = grep { $_->{tick} >= $POSE_FIRST                                && $_->{tick} <= $POSE_LAST } @frames;
	my @originOnly = grep { $_->{tick} >= $ORIGIN_FIRST                              && $_->{tick} <= $ORIGIN_LAST } @frames;
	my @live       = grep { !($_->{tick} >= $POSE_FIRST && $_->{tick} <= $POSE_LAST) && !($_->{tick} >= $ORIGIN_FIRST && $_->{tick} <= $ORIGIN_LAST) } @frames;
	ok(@posed && @originOnly && @live, 'the entity has frames with poses, with an origin only and without')
	  or diag(scalar(@posed) . ' posed, ' . scalar(@originOnly) . ' origin only, ' . scalar(@live) . ' live');

	my @wrong = grep { my ($origin, $yaw) = circle($_->{tick}); !(near($_->{origin}, $origin) && yawNear($_->{angles}, $yaw)) } @posed;
	ok(!@wrong, "in every frame of the poses' ticks the entity is on the newer circle with its angles") or diag(describe(@wrong));
	@wrong = grep { !(near($_->{origin}, [@ORIGIN_ONLY]) && near($_->{angles}, [ 0, 0, 0 ])) } @originOnly;
	ok(!@wrong, "a pose without angles keeps the demo's angles") or diag(describe(@wrong));
	@wrong = grep { !(near($_->{origin}, [@POSE_CENTER]) && near($_->{angles}, [ 0, 0, 0 ])) } @live;
	ok(!@wrong, 'before, between and after the poses the entity is at its own place') or diag(describe(@wrong));
	is([ chases($demo) ], ['10 2'], 'the events are in the demo with the poses');
	return;
}

# ------------------------------------------------------------------ helpers

# Starts recording tf/demos/<name>.dem, replacing an older one.
sub record ($name) {
	$files->clear($name);
	$rcon->run("tv_record demos/$name");
	return;
}

# The demo, or undef with a failed check when it cannot be read.
sub readDemo ($name, %options) {
	my $demo;
	ok(lives { $demo = DemoAddData::Test::Demo->new(file => $files->fetch($name), %options) }, "the demo $name parses") or diag($@);
	return $demo;
}

# Stops the recording; whether the demo was pending right after the stop,
# and the reports of OnDemoRewritten that came within REWRITE seconds.
sub rewritesAfterStop ($name) {
	$rcon->run('sm_demodata_rewrites');
	$rcon->run('tv_stoprecord');
	my $pending = $rcon->run("sm_demodata_pending demos/$name.dem") =~ /pending 1/;
	return ($pending, waitForRewrites());
}

# The reports of OnDemoRewritten that come within REWRITE seconds.
sub waitForRewrites () {
	my @reports;
	my $deadline = time + $REWRITE_SECONDS;
	while (!@reports && time < $deadline) {
		push @reports, $rcon->run('sm_demodata_rewrites') =~ /\[demodata\] rewritten (\S+ \w+)/g;
		sleep($POLL_SECONDS) unless @reports;
	}
	return @reports;
}

# The size of SourceMod's error log, where errorsSince reads on.
sub errorLogEnd () {
	my $reply = $rcon->run('sm_demodata_errors');
	my ($size) = $reply =~ /\[demodata\] error log at (\d+)/;
	die "sm_demodata_errors told no size: $reply\n" unless defined $size;
	return $size;
}

# The lines SourceMod's error log got since errorLogEnd gave the offset.
sub errorsSince ($offset) {
	return $rcon->run("sm_demodata_errors $offset") =~ /^\[demodata\] logged (.*)$/mg;
}

sub changeMap ($map) {
	$rcon->run("changelevel $map");
	waitFor("the map $map", $MAP_SECONDS, sub { $rcon->run('status') =~ /\b\Q$map\E\b/ });
	waitForTestPlugin();
	return;
}

sub waitForTestPlugin () {
	waitFor('the test plugin', $MAP_SECONDS, sub { $rcon->run('sm_demodata_tick') =~ /\[demodata\] demo tick/ });
	return;
}

sub waitForDemoTick ($tick) {
	waitFor("demo tick $tick", $TICK_SECONDS, sub { demoTick() >= $tick });
	return;
}

# Waits until the recording has run that many demo ticks on.
sub waitTicks ($ticks) {
	waitForDemoTick(demoTick() + $ticks);
	return;
}

sub waitFor ($what, $seconds, $isThere) {
	my $deadline = time + $seconds;
	until ($isThere->()) {
		die "no $what within $seconds seconds\n" if time > $deadline;
		sleep($POLL_SECONDS);
	}
	return;
}

sub demoTick () {
	return (demoTickAndSeries())[0];
}

# DemoGetRecordingTick and the records the test plugin's series has left.
sub demoTickAndSeries () {
	my $reply = $rcon->run('sm_demodata_tick');
	my ($tick, $left) = $reply =~ /\[demodata\] demo tick (-?\d+), series left (\d+)/;
	die "sm_demodata_tick told no demo tick: $reply\n" unless defined $tick;
	return ($tick, $left);
}

# DemoIsRecording and the table's InDemo, as 1 or 0.
sub status ($table) {
	my $reply = $rcon->run("sm_demodata_status $table");
	my ($recording, $inDemo) = $reply =~ /recording (\d), in demo (\d)/;
	die "sm_demodata_status told no status: $reply\n" unless defined $inDemo;
	return ($recording, $inDemo);
}

# The server tick of a "[demodata] written at server tick N" reply.
sub writtenTick ($reply) {
	my ($tick) = $reply =~ /\[demodata\] written at server tick (\d+)/;
	die "no server tick in: $reply\n" unless defined $tick;
	return $tick;
}

sub extensionNumber () {
	my ($number) = $rcon->run('sm exts list') =~ /\[(\d+)\] \Q$EXTENSION_NAME\E/;
	return $number;
}

sub cvar ($name) {
	my ($value) = $rcon->run($name) =~ /"\Q$name\E" = "([^"]*)"/;
	die "cvar $name not found\n" unless defined $value;
	return $value;
}

sub poses ($first, $last, $radius) {
	return $rcon->run("sm_demodata_poses $first $last $radius @POSE_CENTER");
}

# The hltv_chase events of a demo as "tick target".
sub chases ($demo) {
	return map { "$_->{tick} $_->{values}{target1}" } $demo->events->@*;
}

# The origin and yaw sm_demodata_poses gives a tick.
sub circle ($tick) {
	my $turn   = ($tick % $POSE_TICKS_PER_TURN) / $POSE_TICKS_PER_TURN * 2 * $PI;
	my @origin = ($POSE_CENTER[0] + $POSE_RADIUS * cos($turn), $POSE_CENTER[1] + $POSE_RADIUS * sin($turn), $POSE_CENTER[2] + $POSE_HEIGHT);
	return (\@origin, $turn * 180 / $PI);
}

sub near ($vector, $expected) {
	return 0 unless defined $vector;
	my @values = ($vector->x, $vector->y, $vector->z);
	return all { abs($values[$_] - $expected->[$_]) <= $ORIGIN_TOLERANCE } 0 .. 2;
}

sub yawNear ($angles, $yaw) {
	return 0 unless defined $angles;
	my $difference = fmod($angles->y - $yaw, 360);
	$difference -= 360 * ($difference <=> 0) if abs($difference) > 180;
	return abs($difference) <= $ANGLE_TOLERANCE && abs($angles->x) <= $ANGLE_TOLERANCE;
}

sub describe (@frames) {
	return join "\n", map { sprintf 'tick %d: origin %s, angles %s', $_->{tick}, vector($_->{origin}), vector($_->{angles}) } @frames[ 0 .. ($#frames < 2 ? $#frames : 2) ];
}

sub vector ($value) {
	return defined $value ? sprintf('(%.1f, %.1f, %.1f)', $value->x, $value->y, $value->z) : 'none';
}

__END__

=head1 NAME

t/e2e.t - End-to-end test of the demoadddata extension

=head1 SYNOPSIS

	DEMO_ADD_DATA_E2E_PORT=27015 DEMO_ADD_DATA_E2E_PASSWORD=secret \
	DEMO_ADD_DATA_E2E_CONTAINER=tf2 prove -v t/e2e.t

=head1 DESCRIPTION

Runs against a running TF2 server that has:

=over

=item * SourceTV enabled (C<tv_enable 1>), with its bot connected, and a
master proxy that may record (C<tv_record>);

=item * the demoadddata extension with its gamedata, and the test plugin
of F<tests/demo-add-data-test/>, compiled with F<scripting/include/>;

=item * the maps C<cp_badlands>, which it runs, and C<cp_sunshine>;

=item * no players and no bots, and RCON on its game port.

=back

The demos are recorded into the server's C<tf/demos>, which the test reads
from a host directory or out of the server's Docker container (see
L</ENVIRONMENT>). The test also reads SourceMod's error log of the day
through the test plugin.

It drives the server over RCON: SourceTV records demos while the test
plugin writes records, adds events and sets poses, and the test reads the
demos back with Games::TF2::Demo, which also shows that they parse as a
whole. It waits for the server by polling the test plugin's
C<sm_demodata_tick> (DemoGetRecordingTick) wherever it can. A run takes
about two minutes; it changes the map to C<cp_sunshine> and back, and
unloads and loads the extension.

=over

=item * the extension is loaded (bails out otherwise);

=item * records: DemoRecord.Length counts the bytes put; a record written
while nothing is recorded is not
recording, and DemoIsRecording, InDemo, DemoGetRecordingTick and
DemoGetRecordingPath tell it; the
demo has the declared tables in their order and every record in order, with
its text or its bytes (also the builder's little-endian numbers), also an
empty one and the one written right before the recording stopped; records of
one tick share its tick, records with the same key in one tick are all
there; the demo ticks of the records are as far apart as the server ticks
they were written in; a record every 7 ticks has demo ticks 7 apart; the
forward of a started recording writes the demo's first record, at tick 0;
the forward of a stopped recording takes no more; keys are folded to lower
case, a name differing only in case is taken, a key that is not UTF-8 is
refused; a table takes no more keys than it was declared with, and says so;
a table declared during a recording is not in that demo;

=item * client records: WriteStringForClient and WriteForClient write for
the SourceTV bot under its user id;

=item * the next demo: that table is in the next demo;

=item * stateful tables: their records start every demo at tick 0, also
those written while nothing was recorded, and an empty record removes a key;

=item * a late load: the extension unloads and loads again during a
recording, which it then stays out of (DemoGetRecordingTick -1, records not
recording);

=item * no declared tables: the demo has none;

=item * too many tables: a demo holds the tables declared first;

=item * another map: on C<cp_sunshine> (other engine tables) the records are
in the right tables;

=item * events: without a recording an event is not recording, ticks before
0 or after the current one are refused, an event longer than 2047 bits is
too long, also one longer than the buffer it is serialized into; the stopped demo is pending until
OnDemoRewritten reports it, then has every event at its tick with its fields,
several of one tick in their order, also the one added in
OnDemoRecordingStopped, and still every record;

=item * no events: a recording without events is never pending and not
rewritten;

=item * a failed rewrite: one that cannot write its temp file reports
failure and leaves the demo as it was;

=item * a restart: a recording restarted on the file of a pending rewrite
drops that rewrite, OnDemoRewritten reports failure and the error log names
the demo; the new recording stays whole, without the old events;

=item * tv_record twice: tv_record of the file being recorded is refused by
the engine, and the recording and its rewrite go on;

=item * an unload: the error log names the demo whose rewrite was pending
when the extension unloaded, and the demo whose recording lost its events,
and both demos stay without them;

=item * poses: without a recording a pose is not recording, ticks before 0
or after the current one are refused, an angle of magnitude 11796480
degrees or more is a native error, a newer pose of an entity and tick
replaces the older one; in the rewritten demo a still entity is on the
circle of its poses in every frame of their ticks, with their angles, at the
origin of a pose without angles with the demo's own angles, and back at its
own place in the frames before, between and after; the events are in it too;

=item * shared stocks: DemoAdd_Utf8Length and DemoAdd_Escape take a byte
that is not UTF-8 as a character of its own, never read or write past the
end of the text and cut between characters; DemoAdd_LoadNameList reads
every line whole, also one longer than a read, and logs a name too long for
the list once.

=back

=head1 ENVIRONMENT

The defaults fit a server on this host with RCON on port 27915, the
password C<tf2dev> and its C<tf/demos> mounted at F<server/demos/> of the
working copy, such as a local test server set up outside the repository.

=over

=item DEMO_ADD_DATA_E2E_HOST, DEMO_ADD_DATA_E2E_PORT, DEMO_ADD_DATA_E2E_PASSWORD

RCON: default 127.0.0.1, 27915 and tf2dev.

=item DEMO_ADD_DATA_E2E_CONTAINER

The server's Docker container. When set, the test copies the demos out of
its C<tf/demos> with C<docker cp> and changes files there with
C<docker exec>.

=item DEMO_ADD_DATA_E2E_DEMOS

The host directory the server's C<tf/demos> is, without a container;
default F<server/demos/> of the working copy. The server must be able to
write into it, and the test removes and creates files in it.

=back

=cut
