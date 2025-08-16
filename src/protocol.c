#include "protocol.h"
#include "csapp.h"
#include "debug.h"

int proto_send_packet(int fd, MZW_PACKET *pkt, void *data)
{
  MZW_PACKET pkt_net = *pkt;
  uint16_t payload_size_host = pkt->size;

  pkt_net.size = htons(pkt->size);
  pkt_net.timestamp_sec = htonl(pkt->timestamp_sec);
  pkt_net.timestamp_nsec = htonl(pkt_net.timestamp_nsec);

  debug("sending packet header");
  if(rio_writen(fd, &pkt_net, sizeof(MZW_PACKET)) != sizeof(MZW_PACKET))
  {
    debug("Failed to send header");
    return -1;
  }
  debug("sent packet header type: %d, fd: %d", pkt->type, fd);

  if(payload_size_host > 0 && data != NULL)
  {
    if(rio_writen(fd, data, payload_size_host) != payload_size_host)
    {
      debug("Failed to send payload");
      return -1;
    }
  }

  return 0;
}

int proto_recv_packet(int fd, MZW_PACKET *pkt, void **datap)
{
  ssize_t n = rio_readn(fd, pkt, sizeof(MZW_PACKET));
  if(n != sizeof(MZW_PACKET))
  {
    debug("Error reading header %s", strerror(errno));
    return -1;
  }

  pkt->size = ntohs(pkt->size);
  pkt->timestamp_sec = ntohl(pkt->timestamp_sec);
  pkt->timestamp_nsec = ntohl(pkt->timestamp_nsec);

  if(pkt->size > 0)
  {
    *datap = Malloc(pkt->size);
    n = rio_readn(fd, *datap, pkt->size);
    if(n != pkt->size)
    {
      Free(*datap);
      return -1;
    }
  } 
  else
  {
    *datap = NULL;
  }
  return 0;
}