// Wait for the service worker registration before querying the Push API.
async function workerPermissions() {
  for (let attempt = 0; attempt < 60 && registration.active?.state !== 'activated'; ++attempt)
    await new Promise(resolve => setTimeout(resolve, 100));
  return {
    worker: registration.active?.state,
    notification: Notification.permission,
    push: await registration.pushManager.permissionState({userVisibleOnly: true})
  };
}

async function showAndClose(tag) {
  await registration.showNotification('Summit worker notification', {tag});
  const notifications = await registration.getNotifications({tag});
  for (const notification of notifications)
    notification.close();
  return notifications.length;
}

// The test runner configures a loopback push service before calling this.
async function subscribeForTest() {
  const keys = await crypto.subtle.generateKey({name: 'ECDSA', namedCurve: 'P-256'}, true, ['sign', 'verify']);
  const applicationServerKey = await crypto.subtle.exportKey('raw', keys.publicKey);
  return registration.pushManager.subscribe({applicationServerKey, userVisibleOnly: true});
}

self.addEventListener('push', event => {
  event.waitUntil(showAndClose('worker-push-delivery'));
});
