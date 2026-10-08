#!/usr/bin/env python3
"""
Zbar Weather Plugin
Displays current weather for configured location
"""
import json
import os
import subprocess
import sys
import time
import urllib.request
import urllib.parse

# ============================================================================
# PLUGIN CONFIGURATION
# ============================================================================
PLUGIN_NAME = "weather"
CONFIG_FILE = os.path.expanduser("~/.config/zbar/weather_location.json")
CACHE_FILE = f"/tmp/zbar_{PLUGIN_NAME}.json"
CACHE_TTL = 300  # 5 minutes

# ============================================================================
# DEFAULT CONFIGURATION
# ============================================================================
DEFAULT_LOCATION = {"name": "Lisboa", "lat": 38.7223, "lon": -9.1393}

# Available cities for quick selection
CITIES = [
    ("Lisboa", 38.7223, -9.1393),
    ("Porto", 41.1579, -8.6291),
    ("Madrid", 40.4168, -3.7038),
    ("Paris", 48.8566, 2.3522),
    ("London", 51.5074, -0.1278),
    ("Berlin", 52.5200, 13.4050),
    ("Rome", 41.9028, 12.4964),
    ("New York", 40.7128, -74.0060),
    ("Tokyo", 35.6762, 139.6503),
    ("Sydney", -33.8688, 151.2093),
]

# ============================================================================
# WEATHER ICONS
# ============================================================================
WEATHER_ICONS = {
    0: "󰖙", 1: "󰖙", 2: "󰖐", 3: "󰖐",
    45: "󰖑", 48: "󰖑",
    51: "󰖗", 53: "󰖗", 55: "󰖗",
    61: "󰖖", 63: "󰖖", 65: "󰖖",
    71: "󰖘", 73: "󰖘", 75: "󰖘",
    80: "󰖗", 81: "󰖗", 82: "󰖗",
    95: "󰖓", 96: "󰖓", 99: "󰖓",
}

# ============================================================================
# HELPER FUNCTIONS
# ============================================================================

def get_config():
    """Load location configuration from file"""
    if os.path.exists(CONFIG_FILE):
        try:
            with open(CONFIG_FILE, 'r') as f:
                return json.load(f)
        except:
            pass
    return DEFAULT_LOCATION

def save_config(name, lat, lon):
    """Save location configuration to file"""
    os.makedirs(os.path.dirname(CONFIG_FILE), exist_ok=True)
    with open(CONFIG_FILE, 'w') as f:
        json.dump({"name": name, "lat": lat, "lon": lon}, f)
    # Invalidate cache when location changes
    if os.path.exists(CACHE_FILE):
        os.remove(CACHE_FILE)

def get_cache():
    """Load cached weather data"""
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
    """Save weather data to cache"""
    try:
        with open(CACHE_FILE, 'w') as f:
            json.dump({"timestamp": time.time(), "data": data}, f)
    except:
        pass

def fetch_weather(lat, lon):
    """Fetch weather from API"""
    url = f"https://api.open-meteo.com/v1/forecast?latitude={lat}&longitude={lon}&current=temperature_2m,weather_code&timezone=auto"
    try:
        with urllib.request.urlopen(url, timeout=5) as resp:
            data = json.loads(resp.read().decode())
            temp = data["current"]["temperature_2m"]
            code = data["current"]["weather_code"]
            icon = WEATHER_ICONS.get(code, "󰖐")
            return f"{icon} {temp:.0f}°C"
    except:
        return "󰖐 --"

def find_zmenu():
    """Find zmenu executable"""
    # Check common locations
    paths = [
        os.path.expanduser("~/Desktop/zmenu/build/zmenu"),
        "/usr/local/bin/zmenu",
        "/usr/bin/zmenu",
    ]
    for p in paths:
        if os.path.exists(p) and os.access(p, os.X_OK):
            return p
    return None

# ============================================================================
# MAIN PLUGIN FUNCTIONS
# ============================================================================

def send_message():
    """Generate and send weather message to bar"""
    location = get_config()
    cache_key = f"{location['lat']:.4f}_{location['lon']:.4f}"
    
    cached = get_cache()
    if cached and cached.get("key") == cache_key:
        weather = cached["weather"]
    else:
        weather = fetch_weather(location["lat"], location["lon"])
        save_cache({"key": cache_key, "weather": weather})
    
    print(f"{weather} {location['name']}")

def click_action():
    """Handle right-click action - open location picker using zmenu"""
    zmenu = find_zmenu()
    if not zmenu:
        # Fallback: just print current location
        loc = get_config()
        print(f"zmenu not found. Current location: {loc['name']}")
        return
    
    # Create menu input for zmenu dmenu mode
    city_names = [city[0] for city in CITIES]
    menu_input = '\n'.join(city_names)
    
    try:
        result = subprocess.run(
            [zmenu, '-d'],
            input=menu_input,
            capture_output=True,
            text=True,
            timeout=60
        )
        
        if result.returncode == 0 and result.stdout.strip():
            selected = result.stdout.strip()
            # Find selected city and save
            for name, lat, lon in CITIES:
                if name == selected:
                    save_config(name, lat, lon)
                    break
    except Exception as e:
        pass

# ============================================================================
# ENTRY POINT
# ============================================================================

if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "--click":
        click_action()
    else:
        send_message()
