import { useState, useRef, useCallback, useEffect } from 'react';
import type { EffectState, LogMessage, MessageType } from '../../types';
import { describeHttpError, isDeadLink, requestCreateRoom, requestEndCall, requestJoinRoom } from './api/callApi';
import { INVITE_LIFETIME } from './constants';
import { useControlChannel } from './hooks/useControlChannel';
import { useMicrophone } from './hooks/useMicrophone';
import { usePushToTalk } from './hooks/usePushToTalk';
import { useSignaling } from './hooks/useSignaling';
import { findRoomId, makeInviteLink, readInvitedRoom, removeInviteFromUrl } from './inviteLink';
import { clearToasts, hideWorkingToast, showToast, showWorkingToast, type ToastKind } from './toasts';
import { createPeerConnection, type PeerConnection } from './webrtc/peerConnection';

const NO_EFFECTS: EffectState = { agc: null, pitch: null, mixing: null };

export const useCallSession = (wsUrl: string, apiUrl: string) => {
  const [messages, setMessages] = useState<LogMessage[]>([]);
  // set while the user waits in the room they created
  const [inviteLink, setInviteLink] = useState<string>('');
  // set while the user can still join the room from the link they opened
  const [invitedRoomId, setInvitedRoomId] = useState<string>(readInvitedRoom);
  const [isInCall, setIsInCall] = useState<boolean>(false);
  const [effects, setEffects] = useState<EffectState>(NO_EFFECTS);
  
  const isMountedRef = useRef<boolean>(true);
  const messageIdRef = useRef<number>(0);
  const sessionIdRef = useRef<string>('');
  const isInCallRef = useRef<boolean>(false);
  const isRoomRequestedRef = useRef<boolean>(false);
  const peerRef = useRef<PeerConnection | null>(null);
  const micPromiseRef = useRef<Promise<void> | null>(null);
  const remoteAudioRef = useRef<HTMLAudioElement | null>(null);

  // results and errors show up as a toast too
  const appendLog = useCallback((text: string, type: MessageType, toastKind?: ToastKind) => {
    if (!isMountedRef.current) return;
    const message = { id: messageIdRef.current++, text, type };
    setMessages((prev) => [...prev, message]);
    if (type === 'received' || type === 'error') showToast(text, toastKind ?? type);
  }, []);

  const { isConnected, isConnecting, openSignaling, closeSignaling, sendSignal } = useSignaling(wsUrl, appendLog);
  const { isMuted, isMutedRef, toggleMute, setRecordingPtt, acquireMic, releaseMic, openMicMeter } = useMicrophone();
  const { attachControlChannel, detachControlChannel, sendControlPacket } = useControlChannel(appendLog, setEffects);

  const handleRecording = useCallback((isRecording: boolean) => {
    setRecordingPtt(isRecording);
    if (isRecording) hideWorkingToast();
  }, [setRecordingPtt]);

  const { isPttActive, setPtt, resetPtt } = usePushToTalk(isInCallRef, isMutedRef, sendControlPacket, handleRecording, showWorkingToast, appendLog);

  const cleanupCall = useCallback(() => {
    releaseMic();
    detachControlChannel();
    if (peerRef.current) {
      peerRef.current.close();
      peerRef.current = null;
    }
    if (remoteAudioRef.current) {
      remoteAudioRef.current.srcObject = null;
    }
    micPromiseRef.current = null;
    resetPtt();
    if (isMountedRef.current) {
      setIsInCall(false);
      setEffects(NO_EFFECTS);
      isInCallRef.current = false;
    }
  }, [releaseMic, detachControlChannel, resetPtt]);

  useEffect(() => {
    isMountedRef.current = true;
    remoteAudioRef.current = new Audio();
    remoteAudioRef.current.autoplay = true;

    return () => {
      isMountedRef.current = false;
      if (remoteAudioRef.current) {
        remoteAudioRef.current.srcObject = null;
        remoteAudioRef.current = null;
      }
      closeSignaling();
      cleanupCall();
    };
  }, [closeSignaling, cleanupCall]);

  // called on the match and again on the offer, which has to wait for the mic. the call may have ended by the
  // time it returns, so compare the result with peerRef
  const initCall = useCallback(async (): Promise<PeerConnection> => {
    const currentPeer = peerRef.current;
    if (currentPeer) {
      await micPromiseRef.current;
      return currentPeer;
    }

    const peer = createPeerConnection({
      onIceCandidate: ({ candidate, sdpMid }) => {
        sendSignal({ session_id: sessionIdRef.current, candidate, sdpMid });
      },
      onRemoteStream: (stream) => {
        appendLog('Received remote media track from partner.', 'system');
        if (remoteAudioRef.current) {
          remoteAudioRef.current.srcObject = stream;
        }
      },
      onDataChannel: attachControlChannel,
    });
    peerRef.current = peer;

    appendLog('Requesting microphone access...', 'system');
    micPromiseRef.current = acquireMic().then((stream) => {
      if (!stream) return;
      peer.addStream(stream);
      appendLog('Microphone access granted.', 'system');
    }).catch((err) => {
      if (peerRef.current !== peer) return;
      appendLog(`Failed to access microphone: ${err}`, 'system');
      appendLog("Can't use your microphone. Your partner can't hear you.", 'error', 'noMic');
    });
    await micPromiseRef.current;
    return peer;
  }, [appendLog, sendSignal, acquireMic, attachControlChannel]);

  const forgetInvite = useCallback(() => {
    setInvitedRoomId('');
    removeInviteFromUrl();
  }, []);

  const handleMatch = useCallback(async (status: string) => {
    setIsInCall(true);
    isInCallRef.current = true;
    setInviteLink('');
    forgetInvite();
    clearToasts();
    appendLog(`Partner matched! Status: ${status}. Waiting for WebRTC initialization...`, 'system');
    await initCall();
  }, [appendLog, initCall, forgetInvite]);

  const handleOffer = useCallback(async (offerSdp: string) => {
    appendLog('Received WebRTC offer, generating answer...', 'system');
    const peer = await initCall();
    if (peerRef.current !== peer) return;

    try {
      const sdp = await peer.acceptOffer(offerSdp);
      if (peerRef.current !== peer) return;
      sendSignal({ session_id: sessionIdRef.current, sdp });
    } catch (err) {
      // hanging up closes the connection, which makes this fail too
      if (peerRef.current === peer) throw err;
    }
  }, [appendLog, initCall, sendSignal]);

  const connectToServer = useCallback(() => {
    clearToasts();
    openSignaling({
      onSessionId: (id) => {
        sessionIdRef.current = id;
      },
      onMatch: handleMatch,
      onDisconnect: (status) => {
        setInviteLink('');
        cleanupCall();
        clearToasts();
        if (status === 'partner_disconnected') {
          appendLog('Your partner left the call.', 'received', 'left');
        } else if (status === 'room_expired') {
          appendLog(`Nobody joined within ${INVITE_LIFETIME}, so your link expired.`, 'error');
        } else {
          appendLog(`Call disconnected by server. Status: ${status}.`, 'system');
        }
      },
      onOffer: handleOffer,
      onIceCandidate: async (candidate) => {
        await peerRef.current?.addIceCandidate(candidate);
      },
      onClose: () => {
        sessionIdRef.current = '';
        setInviteLink('');
        cleanupCall();
        clearToasts();
      },
    });
  }, [openSignaling, appendLog, cleanupCall, handleMatch, handleOffer]);

  useEffect(() => {
    connectToServer();
  }, [connectToServer]);

  const createRoom = useCallback(async () => {
    const sessionId = sessionIdRef.current;
    if (!sessionId || isRoomRequestedRef.current) return;
    isRoomRequestedRef.current = true;
    clearToasts();
    appendLog('Creating a room...', 'sent');
    try {
      const roomId = await requestCreateRoom(apiUrl, sessionId);
      // the room is gone if the connection was lost meanwhile
      if (isMountedRef.current && sessionIdRef.current === sessionId) setInviteLink(makeInviteLink(roomId));
    } catch (err: unknown) {
      appendLog(describeHttpError(err, "Couldn't create a room"), 'error');
    } finally {
      isRoomRequestedRef.current = false;
    }
  }, [apiUrl, appendLog]);

  // the call itself starts with the match, which the server sends to both users
  const joinRoom = useCallback(async (roomId: string) => {
    if (!sessionIdRef.current || isRoomRequestedRef.current) return;
    isRoomRequestedRef.current = true;
    clearToasts();
    appendLog('Joining the call...', 'sent');
    try {
      await requestJoinRoom(apiUrl, sessionIdRef.current, roomId);
    } catch (err: unknown) {
      appendLog(describeHttpError(err, "Couldn't join the call"), 'error');
      if (isMountedRef.current && isDeadLink(err)) forgetInvite();
    } finally {
      isRoomRequestedRef.current = false;
    }
  }, [apiUrl, appendLog, forgetInvite]);

  const joinWithLink = useCallback((link: string) => {
    const roomId = findRoomId(link);
    if (roomId) {
      joinRoom(roomId);
    } else {
      clearToasts();
      appendLog("That's not an invite link.", 'error');
    }
  }, [joinRoom, appendLog]);

  // closes the user's room, even if nobody joined. the server confirms it with a disconnect over the WebSocket
  const leaveRoom = useCallback(async () => {
    if (!sessionIdRef.current) return;
    try {
      await requestEndCall(apiUrl, sessionIdRef.current);
    } catch (err: unknown) {
      appendLog(describeHttpError(err, "Couldn't tell the server that you left"), 'error');
    }
  }, [apiUrl, appendLog]);

  const stopCall = useCallback(async () => {
    const endedPeer = peerRef.current;
    await leaveRoom();
    // the server also ends the call over the WebSocket, so a new one may have started already
    if (peerRef.current && peerRef.current !== endedPeer) return;
    cleanupCall();
    appendLog('Microphone access released and call ended.', 'system');
  }, [leaveRoom, appendLog, cleanupCall]);

  return { messages, isConnected, isConnecting, inviteLink, invitedRoomId, isInCall, isPttActive, isMuted, effects, connectToServer, createRoom, joinRoom, joinWithLink, leaveRoom, stopCall, setPtt, toggleMute, openMicMeter };
};
