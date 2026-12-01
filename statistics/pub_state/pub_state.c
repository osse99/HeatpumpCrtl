/*
 * Publish pump status
 */

#include <mosquitto.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <string.h>
#include <time.h>

#define MAXSENSORS 10
#define TOPIC "heater/pump_status"
#define DEBUG 0

#define LOCK_HEAT "/tmp/heat.lock"
#define LOCK_WATER "/tmp/water.lock"

/* Callback called when the client receives a CONNACK message from the broker. */
void on_connect(struct mosquitto *mosq, void *obj, int reason_code)
{
	/* Print out the connection result. mosquitto_connack_string() produces an
	 * appropriate string for MQTT v3.x clients, the equivalent for MQTT v5.0
	 * clients is mosquitto_reason_string().
	 */
	if (DEBUG)
		printf("on_connect: %s\n", mosquitto_connack_string(reason_code));
	if(reason_code != 0){
		/* If the connection fails for any reason, we don't want to keep on
		 * retrying in this example, so disconnect. Without this, the client
		 * will attempt to reconnect. */
		mosquitto_disconnect(mosq);
	}

	/* You may wish to set a flag here to indicate to your application that the
	 * client is now connected. */
}


/* Callback called when the client knows to the best of its abilities that a
 * PUBLISH has been successfully sent. For QoS 0 this means the message has
 * been completely written to the operating system. For QoS 1 this means we
 * have received a PUBACK from the broker. For QoS 2 this means we have
 * received a PUBCOMP from the broker. */
void on_publish(struct mosquitto *mosq, void *obj, int mid)
{
	if (DEBUG)
		printf("Message with mid %d has been published.\n", mid);
}


int publish_status(struct mosquitto *mosq, int status)
{
	char payload[200];
	int rc;



	// Start and stop, single sensor
	snprintf(payload, sizeof(payload), "{ \"Status\": { \"%s\": \"%d\" } }", status == 1 ? "heat" : "water", status);


	/* Publish the message
	 * mosq - our client instance
	 * *mid = NULL - we don't want to know what the message id for this message is
	 * topic = "example/temperature" - the topic on which this message will be published
	 * payloadlen = strlen(payload) - the length of our payload in bytes
	 * payload - the actual payload
	 * qos = 2 - publish with QoS 2 for this example
	 * retain = false - do not use the retained message feature for this message
	 */
	rc = mosquitto_publish(mosq, NULL, TOPIC , strlen(payload), payload, 2, false);
	if(rc != MOSQ_ERR_SUCCESS){
		fprintf(stderr, "Error publishing: %s\n", mosquitto_strerror(rc));
		return 1;
	}
	return 0;
}


int check_locks(char *filename)
{
	int fd = open(filename, O_RDONLY);
	if (fd == -1) {
		// Om filen inte finns alls, körs definitivt inte resursen
		// printf("Status: STOPPAD (Låsfilen existerar inte)\n");
		return(0);
	}

	struct flock fl;
	memset(&fl, 0, sizeof(fl));
	fl.l_type = F_WRLCK;     // Vi frågar: "Skulle jag kunna sätta ett skrivlås?"
	fl.l_whence = SEEK_SET;
	fl.l_start = 0;
	fl.l_len = 0;

	if (fcntl(fd, F_GETLK, &fl) == -1) {
		perror("Kunde inte kontrollera låsstatus");
		close(fd);
		return(-1);
	}

	if (fl.l_type == F_UNLCK) {
		// Om fcntl ändrade typen till F_UNLCK betyder det att filen var olåst
		// printf("Status: STOPPAD (Filen finns men är inte låst)\n");
	} else {
		// Annars är den låst, och fl.l_pid innehåller resursens Process ID
		// printf("Status: IGÅNG (Körs av process med PID: %d)\n", fl.l_pid);
		close(fd);
		return(1);
	}

	close(fd);
	return(0);
}


int pump_status()
{
	char filename[128];

	strncpy(filename, LOCK_HEAT, sizeof filename);

	switch (check_locks(filename))
	{
		case 0:
			// printf("Ingen värmeproduktion\n");
			strncpy(filename, LOCK_WATER, sizeof filename);


			switch (check_locks(filename))
			{
				case 0:
					//printf("Pumpen står stilla\n");
					return(0);
					break;
				case 1:
					//printf("Varmvattenproduktion\n");
					return(2);
					break;
				default:
					printf("Okänd status\n");
					return(-1);
			}
			break;
		case 1:
			//printf("Värmeproduktion\n");
			return(1);
			break;
		default:
			printf("Okänd status/fel\n");
			return(-1);
	}
}


int main(int argc, char *argv[])
{
	struct mosquitto *mosq;
	int rc, status;

	/* Required before calling other mosquitto functions */
	mosquitto_lib_init();

	/* Create a new client instance.
	 * id = NULL -> ask the broker to generate a client id for us
	 * clean session = true -> the broker should remove old sessions when we connect
	 * obj = NULL -> we aren't passing any of our private data for callbacks
	 */
	mosq = mosquitto_new(NULL, true, NULL);
	if(mosq == NULL){
		fprintf(stderr, "Error: Out of memory.\n");
		exit(-1);
	}

	/* Configure callbacks. This should be done before connecting ideally. */
	mosquitto_connect_callback_set(mosq, on_connect);
	mosquitto_publish_callback_set(mosq, on_publish);

	/* Connect to mosquitto server on port 1883, with a keepalive of 60 seconds.
	 * This call makes the socket connection only, it does not complete the MQTT
	 * CONNECT/CONNACK flow, you should use mosquitto_loop_start() or
	 * mosquitto_loop_forever() for processing net traffic. */
	/* rc = mosquitto_connect(mosq, "test.mosquitto.org", 1883, 60); */
	rc = mosquitto_connect(mosq, "192.168.0.18", 8883, 60);
	if(rc != MOSQ_ERR_SUCCESS){
		mosquitto_destroy(mosq);
		fprintf(stderr, "Error: %s\n", mosquitto_strerror(rc));
		exit(-1);
	}

	/* Run the network loop in a background thread, this call returns quickly. */
	rc = mosquitto_loop_start(mosq);
	if(rc != MOSQ_ERR_SUCCESS){
		mosquitto_destroy(mosq);
		fprintf(stderr, "Error: %s\n", mosquitto_strerror(rc));
		exit(-1);
	}

	/* At this point the client is connected to the network socket, but may not
	 * have completed CONNECT/CONNACK.
	 * It is fairly safe to start queuing messages at this point, but if you
	 * want to be really sure you should wait until after a successful call to
	 * the connect callback.
	 * In this case we know it is 1 second before we start publishing.
	 */

	while(1){
		status=pump_status();
		// printf("Pump status: %d\n", status);
		if (status > 0)
		{
			// printf("Pump status: %d\n", status);
			if (publish_status(mosq, status) == 1)
			{
				mosquitto_lib_cleanup();
				exit(-1);
			}
		}
		sleep(30);
	}
}
