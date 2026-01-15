#include <signal.h>

#include <cstdlib>
#include <exception>
#include <iostream>

#include "pulseproxy/proxy/proxy_server.h"

namespace {

pulseproxy::proxy::ServerControlFlags* g_control_flags = nullptr;

void onSignal(const int signal_number) {
  if (g_control_flags == nullptr) {
    return;
  }

  switch (signal_number) {
    case SIGINT:
    case SIGTERM:
      g_control_flags->stop_requested.store(true);
      break;
    case SIGHUP:
      g_control_flags->reload_requested.store(true);
      break;
    case SIGUSR1:
      g_control_flags->metrics_requested.store(true);
      break;
    default:
      break;
  }
}

void installSignalHandlers(pulseproxy::proxy::ServerControlFlags& control_flags) {
  g_control_flags = &control_flags;

  ::signal(SIGPIPE, SIG_IGN);
  ::signal(SIGINT, onSignal);
  ::signal(SIGTERM, onSignal);
  ::signal(SIGHUP, onSignal);
  ::signal(SIGUSR1, onSignal);
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::cerr << "Usage: pulseproxy <config-file>\n";
    return EXIT_FAILURE;
  }

  pulseproxy::proxy::ServerControlFlags control_flags;
  installSignalHandlers(control_flags);

  try {
    pulseproxy::proxy::ProxyServer server(argv[1], control_flags);
    server.run();
    return EXIT_SUCCESS;
  } catch (const std::exception& ex) {
    std::cerr << "fatal: " << ex.what() << '\n';
    return EXIT_FAILURE;
  }
}
