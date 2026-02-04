#!/usr/bin/env python3
"""
Zbar Music Plugin
Displays currently playing music from MPRIS2 compatible players
"""
import json
import os
import subprocess
import sys
import time

# ============================================================================
# PLUGIN CONFIGURATION
# ============================================================================
PLUGIN_NAME = "music"
CONFIG_FILE = None
CACHE_FILE = f"/tmp/zbar_{PLUGIN_NAME}.json"
CACHE_TTL = 300

# ============================================================================
# HELPER FUNCTIONS
# ============================================================================

def get_cache():
    """Load cached music data"""
    if os.path.exists(CACHE_FILE):
        try:
            with open(CACHE_FILE, 'r') as f:
                cache = json.load(f)
                if (time.time() - cache.get("timestamp", 0)) < CACHE_TTL:
                    return cache.get("data")
        except:
            pass
    return None

def save_cache(data):
    """Save music data to cache"""
    try:
        with open(CACHE_FILE, 'w') as f:
            json.dump({"timestamp": time.time(), "data": data}, f)
    except:
        pass

def get_mpris_players():
    """Get list of MPRIS2 compatible players"""
    try:
        result = subprocess.run(
            ["busctl", "list"],
            capture_output=True,
            text=True,
            timeout=2
        )
        players = []
        for line in result.stdout.split('\n'):
            if 'org.mpris.MediaPlayer2.' in line:
                parts = line.split()
                if parts:
                    players.append(parts[0])
        return players
    except:
        return []

def get_player_metadata(player):
    """Get metadata from MPRIS2 player"""
    try:
        # Get playback status
        status_cmd = [
            "busctl", "get-property",
            player,
            "/org/mpris/MediaPlayer2",
            "org.mpris.MediaPlayer2.Player",
            "PlaybackStatus"
        ]
        status_result = subprocess.run(status_cmd, capture_output=True, text=True, timeout=2)
        
        # Only show if playing
        if "Playing" not in status_result.stdout:
            return None
        
        # Get metadata
        metadata_cmd = [
            "busctl", "get-property",
            player,
            "/org/mpris/MediaPlayer2",
            "org.mpris.MediaPlayer2.Player",
            "Metadata"
        ]
        metadata_result = subprocess.run(metadata_cmd, capture_output=True, text=True, timeout=2)
        
        # Parse metadata (simplified - looks for artist and title)
        output = metadata_result.stdout
        artist = ""
        title = ""
        
        # Extract artist
        if 'xesam:artist' in output:
            lines = output.split('\n')
            for i, line in enumerate(lines):
                if 'xesam:artist' in line and i + 1 < len(lines):
                    artist = lines[i + 1].strip().strip('"')
                    break
        
        # Extract title  
        if 'xesam:title' in output:
            lines = output.split('\n')
            for i, line in enumerate(lines):
                if 'xesam:title' in line and i + 1 < len(lines):
                    title = lines[i + 1].strip().strip('"')
                    break
        
        if title:
            if artist:
                return f"  {artist} - {title}"
            else:
                return f"  {title}"
        
        return None
    except:
        return None

def fetch_music_info():
    """Fetch currently playing music"""
    players = get_mpris_players()
    
    for player in players:
        metadata = get_player_metadata(player)
        if metadata:
            return metadata
    
    # No music playing
    return "  No music playing"

# ============================================================================
# MAIN PLUGIN FUNCTIONS
# ============================================================================

def send_message():
    """Generate and send music message to bar"""
    # Try to get from cache first
    cached = get_cache()
    if cached:
        music = cached
    else:
        # Cache miss - fetch fresh data
        music = fetch_music_info()
        save_cache(music)
    
    print(music)

def click_action():
    """Handle right-click action - could open music player control"""
    # Future: could open a popup to control playback (play/pause/next/prev)
    pass

# ============================================================================
# ENTRY POINT
# ============================================================================

if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--click":
        click_action()
    else:
        send_message()
