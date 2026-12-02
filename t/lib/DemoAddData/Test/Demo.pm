# Copyright 2026 ETF2L Contributors, Dave

use v5.36;
use Object::Pad 0.800;

class DemoAddData::Test::Demo {
	use Games::TF2::Demo;
	use Readonly;

	# The string tables the engine writes into every TF2 demo; the demo's
	# other tables are the extension's.
	Readonly my %ENGINE_TABLES => map { $_ => 1 } qw(
	  downloadables modelprecache genericprecache soundprecache decalprecache instancebaseline lightstyles userinfo
	  DynamicModels server_query_info ParticleEffectNames EffectDispatch VguiScreen Materials InfoPanel Scenes
	  ServerMapCycle ServerPopFiles ServerMapCycleMvM GameRulesCreation
	);

	field $file       :param;
	field $eventNames :param = [];
	field $entity     :param = undef;

	field $tables  : reader = [];
	field $records : reader = [];
	field $events  : reader = [];
	field $poses   : reader = [];

	ADJUST {
		my $demo    = Games::TF2::Demo->new(file => $file, entities => defined $entity ? 1 : 0, temp_entities => 0, sounds => 0);
		my $handler = DemoAddData::Test::Demo::Handler->new(demo => $demo, eventNames => $eventNames, isEngineTable => \%ENGINE_TABLES);
		while ($demo->step($handler)) {
			my $frameTick = $handler->takeEntityFrameTick;
			next unless defined $entity && defined $frameTick;
			my $posed = $demo->entity($entity);
			next unless defined $posed;
			push $poses->@*,
			  {
				tick   => $frameTick,
				origin => $posed->prop('DT_BaseEntity.m_vecOrigin'),
				angles => $posed->prop('DT_BaseEntity.m_angRotation'),
			  };
		}
		$tables  = [ grep { defined && !$ENGINE_TABLES{$_} } $demo->string_tables ];
		$records = $handler->records;
		$events  = $handler->events;
	}

	# The records of a table (and key), in the demo's order.
	method recordsOf ($table, $key = undef) {
		return grep { $_->{table} eq $table && (!defined $key || $_->{key} eq $key) } $records->@*;
	}

	# The data of those records.
	method texts ($table, $key = undef) {
		return map { $_->{data} } $self->recordsOf($table, $key);
	}
}

class DemoAddData::Test::Demo::Handler : does(Games::TF2::Demo::Handler) {
	use Readonly;

	Readonly my $ENTITY_MESSAGE => 'PacketEntities';

	field $demo          :param;
	field $eventNames    :param;
	field $isEngineTable :param;

	field $records : reader = [];
	field $events  : reader = [];
	field $entityFrameTick;

	# The demo tick of the last frame with entities since the last call.
	method takeEntityFrameTick () {
		my $tick = $entityFrameTick;
		undef $entityFrameTick;
		return $tick;
	}

	method on_string_table_changed ($change) {
		return if $isEngineTable->{$change->table};
		my $table = $demo->string_table($change->table);
		push $records->@*,
		  {
			tick  => $change->demo_tick,
			table => $change->table,
			key   => $table->text($change->index),
			data  => $table->user_data($change->index) // '',
		  };
		return;
	}

	method on_game_event ($event) {
		return unless grep { $_ eq $event->name } $eventNames->@*;
		push $events->@*, {tick => $event->demo_tick, name => $event->name, values => $event->values};
		return;
	}

	method on_message ($message) {
		$entityFrameTick = $message->demo_tick if ($message->name // '') eq $ENTITY_MESSAGE;
		return;
	}
}

1;

__END__

=head1 NAME

DemoAddData::Test::Demo - What the end-to-end test reads from a demo

=head1 SYNOPSIS

	my $demo = DemoAddData::Test::Demo->new( file => 'e2e-poses.dem', eventNames => ['hltv_chase'], entity => 93 );
	say scalar $demo->tables->@*, ' tables';
	say "$_->{tick} $_->{key}" foreach $demo->recordsOf('e2e');

=head1 DESCRIPTION

Reads a demo whole with Games::TF2::Demo when it is constructed, and dies
like Games::TF2::Demo when the demo cannot be read.

=head1 CONSTRUCTOR

=over

=item file

The demo file.

=item eventNames

Names of game events to collect, default none.

=item entity

An entity index whose pose to collect, default none (entities are not
decoded then).

=back

=head1 METHODS

=head2 tables

The extension's tables, in their order: the demo's string tables without
those the engine writes into every TF2 demo.

=head2 records

Every record of the extension's tables in the demo's order, each a hash of
C<tick> (the demo tick), C<table>, C<key> and C<data> (the bytes, empty for
an empty record).

=head2 recordsOf, texts

The records of a table, with a key if given, and their data.

=head2 events

The game events of the names asked for, in the demo's order, each a hash of
C<tick>, C<name> and C<values>.

=head2 poses

The entity in every frame with entities in which it is in the demo, each a
hash of C<tick>, C<origin> and C<angles> (Games::TF2::Demo::Vector).

=cut
