// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "network/connection.h"
#include "network/mtp/impl.h"

#ifdef USE_NGTCP2_QUIC
#include "network/quic_connection.h"
#endif

namespace con
{

IConnection *createMTP(bool is_server, UDPSocket &&socket, PeerHandler *handler,
		TransportType transport)
{
	if (transport == TransportType::QUIC) {
#ifdef USE_NGTCP2_QUIC
		return createQUIC(CONNECTION_TIMEOUT, socket.GetLocalAddress().isIPv6(), handler);
#endif
	}
	// safe minimum across internet networks for ipv4 and ipv6
	constexpr u32 MAX_PACKET_SIZE = 512;
	return new con::Connection(MAX_PACKET_SIZE, CONNECTION_TIMEOUT, std::move(socket), is_server, handler);
}

} // namespace con
