# Copyright 2026 ETF2L Contributors, Dave

use v5.36;
use Object::Pad 0.800;

class DemoAddData::Test::DemoFiles {
	use Capture::Tiny qw(capture);
	use File::Path    qw(make_path);
	use File::Temp    qw(tempdir);
	use Readonly;

	Readonly my $SERVER_DEMOS => '/home/tf2/server/tf/demos';
	Readonly my $BLOCKER      => '.rewrite.tmp';

	field $directory :param = undef;
	field $container :param = undef;
	field $scratch;

	ADJUST {
		die "DemoFiles: give exactly one of directory and container\n" unless defined $directory xor defined $container;
		if (defined $container) {
			$scratch = tempdir(CLEANUP => 1);
			$self->_docker('exec', $container, 'mkdir', '-p', $SERVER_DEMOS);
		}
	}

	# Removes an older demo of the name, before it is recorded anew.
	method clear ($name) {
		return $self->_docker('exec', $container, 'rm', '-f', "$SERVER_DEMOS/$name.dem") if defined $container;
		my $path = "$directory/$name.dem";
		unlink $path or die "DemoFiles: cannot remove $path: $!\n" if -e $path;
		return;
	}

	# The demo of the name as a local file.
	method fetch ($name) {
		return "$directory/$name.dem" if defined $directory;
		my $path = "$scratch/$name.dem";
		$self->_docker('cp', "$container:$SERVER_DEMOS/$name.dem", $path);
		return $path;
	}

	# Puts a directory where the rewrite of the demo writes its temp file, so
	# that the rewrite fails; unblock takes it away.
	method block ($name) {
		return $self->_docker('exec', $container, 'mkdir', '-p', "$SERVER_DEMOS/$name.dem$BLOCKER") if defined $container;
		make_path("$directory/$name.dem$BLOCKER");
		return;
	}

	method unblock ($name) {
		return $self->_docker('exec', $container, 'rmdir', "$SERVER_DEMOS/$name.dem$BLOCKER") if defined $container;
		rmdir "$directory/$name.dem$BLOCKER" or die "DemoFiles: cannot remove the blocker of $name: $!\n";
		return;
	}

	method _docker (@arguments) {
		my ($stdout, $stderr, $exit) = capture { system('docker', @arguments) };
		die "DemoFiles: docker @arguments failed: $stderr\n" unless $exit == 0;
		return;
	}
}

1;

__END__

=head1 NAME

DemoAddData::Test::DemoFiles - The demos the server records, as local files

=head1 SYNOPSIS

	my $files = DemoAddData::Test::DemoFiles->new( directory => '/srv/tf2/tf/demos' );
	my $files = DemoAddData::Test::DemoFiles->new( container => 'tf2' );
	$files->clear('e2e-records');
	$rcon->run('tv_record demos/e2e-records');
	...
	my $path = $files->fetch('e2e-records');

=head1 DESCRIPTION

The server records into its C<tf/demos>. Locally that is a host directory
(C<directory>); in CI the demos are copied out of the server's container
(C<container>), with C<docker cp>, into a temporary directory. With a
container, the constructor creates C<tf/demos> in it.

=head1 METHODS

=head2 clear

Removes the demo of the name, if there is one.

=head2 fetch

The local path of the demo of the name.

=head2 block, unblock

Put a directory where the rewrite of the demo writes its temp file
(C<< <demo>.rewrite.tmp >>), so that it fails, and take it away again.

=cut
