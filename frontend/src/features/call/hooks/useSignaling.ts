import { useCallback, useRef, useState } from 'react';
import {
  ApiResponsePacketSchema,
  ConnectionPacketSchema,
  IcePacketSchema,
  SdpPacketSchema,
  type AppendLog,
  type IcePacket,
  type SdpPacket
} from '../../../types';

interface SignalingHandlers {
  onSessionId: (sessionId: string) => void;
  onMatch: (status: string) => Promise<void>;
  onDisconnect: (status: string) => void;
  onOffer: (sdp: string) => Promise<void>;
  onIceCandidate: (candidate: RTCIceCandidateInit) => Promise<void>;
  onClose: () => void;
}

const handlePacket = async (rawPacket: unknown, handlers: SignalingHandlers) => {
  const apiParsed = ApiResponsePacketSchema.safeParse(rawPacket);
  if (apiParsed.success && apiParsed.data.type === 'api_response') {
    const { action, status } = apiParsed.data;
    if (action === 'match') {
      await handlers.onMatch(status);
    } else if (action === 'disconnect') {
      handlers.onDisconnect(status);
    }
    return;
  }

  const sdpParsed = SdpPacketSchema.safeParse(rawPacket);
  if (sdpParsed.success) {
    await handlers.onOffer(sdpParsed.data.sdp);
    return;
  }

  const iceParsed = IcePacketSchema.safeParse(rawPacket);
  if (iceParsed.success) {
    const { candidate, sdpMid } = iceParsed.data;
    await handlers.onIceCandidate({ candidate, sdpMid: sdpMid ?? null });
    return;
  }

  // has to stay last: it would also match an SDP or ICE packet
  const connParsed = ConnectionPacketSchema.safeParse(rawPacket);
  if (connParsed.success) {
    handlers.onSessionId(connParsed.data.session_id);
  }
};

export const useSignaling = (wsUrl: string, appendLog: AppendLog) => {
  const [isConnected, setIsConnected] = useState<boolean>(false);
  const wsRef = useRef<WebSocket | null>(null);

  const closeSignaling = useCallback(() => {
    if (wsRef.current) {
      wsRef.current.onopen = null;
      wsRef.current.onmessage = null;
      wsRef.current.onclose = null;
      wsRef.current.close();
      wsRef.current = null;
    }
  }, []);

  const openSignaling = useCallback((handlers: SignalingHandlers) => {
    const readyState = wsRef.current?.readyState;
    if (readyState === WebSocket.CONNECTING || readyState === WebSocket.OPEN) return;
    closeSignaling();

    const ws = new WebSocket(wsUrl);
    wsRef.current = ws;
    let wasOpen = false;

    ws.onopen = () => {
      wasOpen = true;
      setIsConnected(true);
      appendLog('WebSocket connected. Waiting for connection target.', 'system');
    };

    ws.onmessage = async (event) => {
      try {
        await handlePacket(JSON.parse(event.data), handlers);
      } catch (err) {
        appendLog(`Error processing message: ${err}`, 'error');
      }
    };

    // also runs after a failed connection, so there's no need for onerror
    ws.onclose = () => {
      setIsConnected(false);
      handlers.onClose();
      appendLog(wasOpen ? 'Lost the connection to the server.' : "Couldn't reach the server.", 'error');
      wsRef.current = null;
    };
  }, [wsUrl, appendLog, closeSignaling]);

  const sendSignal = useCallback((packet: SdpPacket | IcePacket) => {
    if (wsRef.current?.readyState === WebSocket.OPEN) {
      wsRef.current.send(JSON.stringify(packet));
    }
  }, []);

  return { isConnected, openSignaling, closeSignaling, sendSignal };
};
