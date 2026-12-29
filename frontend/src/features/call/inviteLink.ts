// an invite link is this page's address with the room's ID in it
const ROOM_PARAM = 'room';

export const makeInviteLink = (roomId: string): string => {
  const url = new URL(window.location.pathname, window.location.origin);
  url.searchParams.set(ROOM_PARAM, roomId);
  return url.href;
};

// empty if there's no invite link in the text. it works without the http:// too, since the UI shows links that way
export const findRoomId = (text: string): string => text.match(new RegExp(`[?&]${ROOM_PARAM}=([^&#\\s]+)`))?.[1] ?? '';

// empty if the page wasn't opened with an invite link
export const readInvitedRoom = (): string => findRoomId(window.location.search);

// each link works once, so a refresh shouldn't offer to join again
export const removeInviteFromUrl = () => window.history.replaceState(null, '', window.location.pathname);
