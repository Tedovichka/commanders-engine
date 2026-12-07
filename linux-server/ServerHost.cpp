// The host of the game servers of a game node (AuthoritativeServer::runHost): it has loaded the game, and
// it starts each game in a fork of itself, which runs the game as a server process of its own would. The
// forks share the memory of the loaded game with the host and with each other until they change it, and a
// game starts without loading the game again.
//
// The node talks to the host over a Unix socket, a line for each connection:
//   start <config>\t<output>   a game with that config, its output into that file: "ok <pid>"
//   stop <pid>                 kills a game of this host: "ok"
//   list                       the games that run: "ok <pid> <pid> ..."
//   checksum                   the checksum of the data of the game, which a client must have: "ok <hex>"
// The host goes when the node goes, which it sees by its parent; the games run on, as they would without a
// host. Not PR_SET_PDEATHSIG: that comes when the thread that started the host ends, and a thread of the
// pool of the node that started it may end any time.
#include <cerrno>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>

#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

namespace
{
volatile sig_atomic_t s_stop = 0;

void onStop(int)
{
	s_stop = 1;
}

void hostLog(const char* format, ...)
{
	va_list args;
	va_start(args, format);
	std::fputs("[host] ", stdout);
	std::vfprintf(stdout, format, args);
	std::fputc('\n', stdout);
	std::fflush(stdout);
	va_end(args);
}

// One line of a client, without its end, within two seconds.
bool readLine(int fd, std::string& line)
{
	line.clear();
	char c;
	while (line.size() < 8192)
	{
		pollfd ready = { fd, POLLIN, 0 };
		if (poll(&ready, 1, 2000) <= 0)
			return false;
		const ssize_t n = read(fd, &c, 1);
		if (n <= 0)
			return false;
		if (c == '\n')
			return true;
		line += c;
	}
	return false;
}

void reply(int fd, const std::string& text)
{
	const std::string line = text + "\n";
	size_t sent = 0;
	while (sent < line.size())
	{
		const ssize_t n = write(fd, line.data() + sent, line.size() - sent);
		if (n <= 0)
			return;
		sent += static_cast<size_t>(n);
	}
}

// The ends of the games that ended, which the host reaps so that none stays a zombie.
void reapGames(std::set<pid_t>& games)
{
	int status = 0;
	pid_t pid;
	while ((pid = waitpid(-1, &status, WNOHANG)) > 0)
	{
		games.erase(pid);
		if (WIFSIGNALED(status))
			hostLog("game %d ended by signal %d", static_cast<int>(pid), WTERMSIG(status));
		else
			hostLog("game %d ended with exit code %d", static_cast<int>(pid), WEXITSTATUS(status));
	}
}
} // namespace

int RunServerHost(const char* socketPath, int (*runGame)(const char* configPath), unsigned dataChecksum)
{
	const pid_t node = getppid();
	std::signal(SIGTERM, onStop);
	std::signal(SIGINT, onStop);
	std::signal(SIGPIPE, SIG_IGN);

	sockaddr_un address;
	std::memset(&address, 0, sizeof(address));
	address.sun_family = AF_UNIX;
	if (std::strlen(socketPath) >= sizeof(address.sun_path))
	{
		hostLog("the path of the socket is too long: %s", socketPath);
		return 1;
	}
	std::strcpy(address.sun_path, socketPath);
	const int listener = socket(AF_UNIX, SOCK_STREAM, 0);
	unlink(socketPath);
	// Only this user talks to the host.
	const mode_t mask = umask(077);
	const bool bound = listener >= 0 && bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0 && listen(listener, 64) == 0;
	umask(mask);
	if (!bound)
	{
		hostLog("cannot listen on %s: %s", socketPath, std::strerror(errno));
		return 1;
	}
	hostLog("ready on %s", socketPath);

	std::set<pid_t> games;
	while (!s_stop && getppid() == node)
	{
		reapGames(games);
		pollfd ready = { listener, POLLIN, 0 };
		if (poll(&ready, 1, 500) <= 0)
			continue;
		const int client = accept(listener, nullptr, nullptr);
		if (client < 0)
			continue;
		std::string line;
		if (!readLine(client, line))
		{
			close(client);
			continue;
		}
		if (line.compare(0, 6, "start ") == 0)
		{
			const size_t tab = line.find('\t', 6);
			const std::string config = line.substr(6, tab == std::string::npos ? std::string::npos : tab - 6);
			const std::string output = tab == std::string::npos ? std::string() : line.substr(tab + 1);
			std::fflush(nullptr);
			const pid_t pid = fork();
			if (pid == 0)
			{
				// The game: a process of its own, also for the signals of the terminal, with its output in its file.
				close(listener);
				close(client);
				std::signal(SIGTERM, SIG_DFL);
				std::signal(SIGINT, SIG_DFL);
				std::signal(SIGPIPE, SIG_DFL);
				setsid();
				if (!output.empty())
				{
					const int out = open(output.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
					if (out >= 0)
					{
						dup2(out, STDOUT_FILENO);
						dup2(out, STDERR_FILENO);
						close(out);
					}
				}
				const int code = runGame(config.c_str());
				std::fflush(nullptr);
				_exit(code);
			}
			if (pid < 0)
			{
				reply(client, std::string("error ") + std::strerror(errno));
			}
			else
			{
				games.insert(pid);
				hostLog("game %d started with %s", static_cast<int>(pid), config.c_str());
				reply(client, "ok " + std::to_string(pid));
			}
		}
		else if (line.compare(0, 5, "stop ") == 0)
		{
			const pid_t pid = static_cast<pid_t>(std::atoi(line.c_str() + 5));
			// Only its own games: a number that went free may belong to another process by now.
			if (games.count(pid) != 0 && kill(pid, SIGKILL) == 0)
				reply(client, "ok");
			else
				reply(client, "error no such game of this host");
		}
		else if (line == "checksum")
		{
			char text[16];
			std::snprintf(text, sizeof(text), "ok %08X", dataChecksum);
			reply(client, text);
		}
		else if (line == "list")
		{
			reapGames(games);
			std::string pids = "ok";
			for (pid_t pid : games)
				pids += " " + std::to_string(pid);
			reply(client, pids);
		}
		else
		{
			reply(client, "error unknown command");
		}
		close(client);
	}
	close(listener);
	unlink(socketPath);
	hostLog("stopped, %u games run on", static_cast<unsigned>(games.size()));
	return 0;
}
