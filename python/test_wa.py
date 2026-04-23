import asyncio
import aiohttp
import os

CALLMEBOT_URL = "https://api.callmebot.com/whatsapp.php"

async def test_wa():
    wa_num = os.getenv("WA_NUMBER", "")
    wa_key = os.getenv("WA_API_KEY", "")
    
    if not wa_num or not wa_key:
        print("Error: WA_NUMBER or WA_API_KEY not set.")
        return

    message = "XAUUSD SNIPER TEST - Connection is ACTIVE."
    
    async with aiohttp.ClientSession() as session:
        params = {"phone": wa_num, "text": message, "apikey": wa_key}
        print(f"Sending test message to {wa_num}...")
        async with session.get(CALLMEBOT_URL, params=params) as r:
            text = await r.text()
            if r.status == 200:
                print(f"Success! Status: {r.status}")
            else:
                print(f"Failed. Status: {r.status}")
                print(text.encode('utf-8'))

if __name__ == "__main__":
    asyncio.run(test_wa())
