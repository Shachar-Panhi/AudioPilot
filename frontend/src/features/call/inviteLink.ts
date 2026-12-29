// an invite link is this page's address with the room's ID in it
const ROOM_PARAM = 'room';

export const makeInviteLink = (roomId: string): string => {
  const url = new URL(window.location.pathname, window.location.origin);
  url.searchParams.set(ROOM_PARAM, roomId);
  return url.href;
};

// empty if the page wasn't opened with an invite link
export const readInvitedRoom = (): string => new URLSearchParams(window.location.search).get(ROOM_PARAM) ?? '';

// each link works once, so a refresh shouldn't offer to join again
export const removeInviteFromUrl = () => window.history.replaceState(null, '', window.location.pathname);
