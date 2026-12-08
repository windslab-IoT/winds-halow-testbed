'use strict';
'require view';

// Replaces the Morse Micro "Home" page: opens the WiNDS Lab dashboard,
// passing the current LuCI login so the user does not sign in twice.
return view.extend({
	render: function() {
		var sid = (L.env && L.env.sessionid) ? L.env.sessionid : '';
		window.top.location.replace('/halow/' + (sid ? '#s=' + sid : ''));
		return E('p', {}, 'Opening WiNDS Lab dashboard…');
	},
	handleSave: null,
	handleSaveApply: null,
	handleReset: null
});
